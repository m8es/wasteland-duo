#![cfg_attr(not(debug_assertions), windows_subsystem = "windows")]

mod apple;
mod games;
mod phone;

use apple::{Question, Signer};
use eframe::egui::{self, Align, Color32, CornerRadius, Layout, Margin, RichText, Stroke, vec2};
use games::Game;
use isideload::auth::apple_account::TwoFactorCallbackResponse;
use phone::{Link, Phone};
use serde::{Deserialize, Serialize};
use std::{
    collections::HashMap,
    path::PathBuf,
    sync::{
        Arc, Mutex,
        atomic::{AtomicBool, Ordering},
    },
    time::{Duration, SystemTime, UNIX_EPOCH},
};

const IPA: &[u8] = include_bytes!(concat!(env!("OUT_DIR"), "/app.ipa"));

const BACK: Color32 = Color32::from_rgb(24, 22, 18);
const CARD: Color32 = Color32::from_rgb(38, 35, 28);
const LINE: Color32 = Color32::from_rgb(74, 66, 48);
const AMBER: Color32 = Color32::from_rgb(240, 180, 70);
const TEXT: Color32 = Color32::from_rgb(236, 228, 208);
const SOFT: Color32 = Color32::from_rgb(168, 158, 134);
const GREEN: Color32 = Color32::from_rgb(130, 200, 110);
const RED: Color32 = Color32::from_rgb(240, 120, 90);

fn now() -> i64 {
    SystemTime::now().duration_since(UNIX_EPOCH).map(|d| d.as_secs() as i64).unwrap_or(0)
}

#[derive(Serialize, Deserialize, Default, Clone)]
#[serde(default)]
struct Kept {
    email: String,
    remember: bool,
    /// Per phone: when the app stops starting, in seconds since 1970.
    ends: HashMap<String, i64>,
    folders: Vec<PathBuf>,
}

fn kept_path() -> PathBuf {
    let base = std::env::var_os("APPDATA").map(PathBuf::from).unwrap_or_else(std::env::temp_dir);
    base.join("Wasteland Duo").join("installer.json")
}

impl Kept {
    fn load() -> Self {
        std::fs::read(kept_path()).ok().and_then(|d| serde_json::from_slice(&d).ok()).unwrap_or(Kept { remember: true, ..Default::default() })
    }
    fn save(&self) {
        let path = kept_path();
        let _ = std::fs::create_dir_all(path.parent().unwrap());
        let _ = std::fs::write(path, serde_json::to_vec_pretty(self).unwrap_or_default());
    }
}

#[derive(Default)]
struct Shared {
    link: Link,
    searching: bool,
    games: Vec<(Game, bool)>,
    /// What is running now: a line of words and how far it is.
    work: Option<(String, f32)>,
    error: Option<(String, String)>,
    question: Option<Question>,
    signer: Option<Signer>,
    /// The page after a finished run.
    finished: Option<bool>,
    /// Files added to games that were on the phone already.
    added: usize,
    kept: Kept,
}

struct App {
    shared: Arc<Mutex<Shared>>,
    stop: Arc<AtomicBool>,
    runtime: tokio::runtime::Runtime,
    password: String,
    code: String,
    picked: Vec<bool>,
}

fn main() -> eframe::Result {
    let _ = rustls::crypto::ring::default_provider().install_default();
    let _ = isideload::init();
    if let Some(dir) = kept_path().parent() {
        let _ = std::fs::create_dir_all(dir);
        if let Ok(file) = std::fs::File::create(dir.join("log.txt")) {
            let _ = tracing_subscriber::fmt().with_ansi(false).with_writer(Mutex::new(file)).with_max_level(tracing::Level::INFO).try_init();
        }
    }
    let icon = eframe::icon_data::from_png_bytes(include_bytes!("../icon.png")).unwrap_or_default();
    let options = eframe::NativeOptions {
        viewport: egui::ViewportBuilder::default().with_inner_size([660.0, 780.0]).with_min_inner_size([560.0, 520.0]).with_title("Wasteland Duo").with_icon(icon),
        ..Default::default()
    };
    eframe::run_native("Wasteland Duo", options, Box::new(|cc| Ok(Box::new(App::new(cc)))))
}

impl App {
    fn new(cc: &eframe::CreationContext<'_>) -> Self {
        look(&cc.egui_ctx);
        let kept = Kept::load();
        let password = if kept.remember && !kept.email.is_empty() { apple::remembered(&kept.email).unwrap_or_default() } else { String::new() };
        let shared = Arc::new(Mutex::new(Shared { searching: true, kept, ..Default::default() }));
        let runtime = tokio::runtime::Runtime::new().expect("no worker threads");

        // Watch the cable.
        let (state, ctx) = (shared.clone(), cc.egui_ctx.clone());
        runtime.spawn(async move {
            loop {
                if state.lock().unwrap().work.is_none() {
                    let link = match demo() {
                        Some(link) => link,
                        None => phone::look().await,
                    };
                    let mut s = state.lock().unwrap();
                    if s.link != link && s.work.is_none() {
                        choose(&mut s.games, &link);
                        s.link = link;
                        ctx.request_repaint();
                    }
                }
                tokio::time::sleep(Duration::from_secs(2)).await;
            }
        });

        // Find the games.
        let (state, ctx) = (shared.clone(), cc.egui_ctx.clone());
        std::thread::spawn(move || {
            let mut found = games::find();
            let folders = state.lock().unwrap().kept.folders.clone();
            for folder in folders {
                if let Some(game) = games::look_at(&folder)
                    && !found.iter().any(|g| g.folder == game.folder)
                {
                    found.push(game);
                }
            }
            found.sort_by_key(|g| g.order);
            let mut s = state.lock().unwrap();
            s.games = found.into_iter().map(|g| (g, false)).collect();
            let link = s.link.clone();
            choose(&mut s.games, &link);
            s.searching = false;
            ctx.request_repaint();
        });

        App { shared, stop: Arc::new(AtomicBool::new(false)), runtime, password, code: String::new(), picked: Vec::new() }
    }

    fn add_folder(&self, ctx: &egui::Context) {
        let (state, ctx) = (self.shared.clone(), ctx.clone());
        std::thread::spawn(move || {
            let Some(folder) = rfd::FileDialog::new().set_title("Pick the folder the game is in").pick_folder() else { return };
            let game = games::look_at(&folder);
            let mut s = state.lock().unwrap();
            match game {
                Some(game) => {
                    s.games.retain(|(g, _)| g.folder != game.folder);
                    s.games.push((game, true));
                    s.games.sort_by_key(|(g, _)| g.order);
                    s.kept.folders.push(folder);
                    s.kept.save();
                }
                None => s.error = Some(("There is no Fallout game in that folder. Pick the one that has master.dat and critter.dat in it.".into(), folder.display().to_string())),
            }
            ctx.request_repaint();
        });
    }

    fn start(&mut self, ctx: &egui::Context, phone: Phone, install: bool, games: Vec<Game>) {
        self.stop.store(false, Ordering::Relaxed);
        let (state, ctx, stop) = (self.shared.clone(), ctx.clone(), self.stop.clone());
        let password = self.password.clone();
        let email = {
            let mut s = state.lock().unwrap();
            s.error = None;
            s.added = 0;
            s.work = Some(("Getting ready".into(), 0.0));
            if s.kept.remember {
                apple::remember(&s.kept.email, &password);
            } else {
                apple::forget(&s.kept.email);
            }
            s.kept.save();
            s.kept.email.clone()
        };
        self.runtime.spawn(async move {
            let say = {
                let (state, ctx) = (state.clone(), ctx.clone());
                move |words: &str, part: f32| {
                    state.lock().unwrap().work = Some((words.to_string(), part));
                    ctx.request_repaint();
                }
            };
            let result = run(&state, &ctx, &stop, &say, phone, install, games, &email, &password).await;
            let mut s = state.lock().unwrap();
            s.work = None;
            s.question = None;
            match result {
                Ok(()) => s.finished = Some(install),
                Err(e) => {
                    tracing::error!("{} / {}", e.0, e.1);
                    s.error = Some(e);
                }
            }
            ctx.request_repaint();
        });
    }
}

type Failure = (String, String);

#[allow(clippy::too_many_arguments)]
async fn run(
    state: &Arc<Mutex<Shared>>,
    ctx: &egui::Context,
    stop: &AtomicBool,
    say: &(impl Fn(&str, f32) + Send + Sync),
    phone: Phone,
    install: bool,
    games: Vec<Game>,
    email: &str,
    password: &str,
) -> Result<(), Failure> {
    let failed = |e: String| -> Failure { (apple::plain(&e), e) };
    let (provider, _) = phone::provider(Some(&phone.udid))
        .await
        .map_err(|e| failed(format!("{e:?}")))?
        .ok_or_else(|| -> Failure { ("The iPhone isn't connected any more. Plug it in again.".into(), String::new()) })?;

    if install {
        say("Signing in with Apple", 0.02);
        let ready = state.lock().unwrap().signer.take();
        let mut signer = match ready.filter(|s| s.get_email().eq_ignore_ascii_case(email.trim())) {
            Some(signer) => signer,
            None => {
                let (state, ctx) = (state.clone(), ctx.clone());
                apple::sign_in(
                    email,
                    password,
                    Arc::new(move |question| {
                        state.lock().unwrap().question = Some(question);
                        ctx.request_repaint();
                    }),
                )
                .await
                .map_err(|e| failed(format!("{e:?}")))?
            }
        };

        say("Signing the app for your iPhone", 0.1);
        let ipa = the_app().map_err(|e| -> Failure { (e, String::new()) })?;
        let ends = apple::install(&mut signer, &provider, &phone.name, &phone.udid, &ipa, |p| {
            say(if p < 0.6 { "Signing the app for your iPhone" } else { "Putting the app on your iPhone" }, p)
        })
        .await
        .map_err(|e| failed(format!("{e:?}")))?;
        let mut s = state.lock().unwrap();
        s.signer = Some(signer);
        s.kept.ends.insert(phone.udid.clone(), ends.unwrap_or(now() + 7 * 86400));
        s.kept.save();
    }

    // Games already on the phone get the files that they lack.
    let old: Vec<Game> = {
        let s = state.lock().unwrap();
        s.games.iter().map(|(g, _)| g).filter(|g| phone.games.contains(&g.folder) && !games.iter().any(|new| new.folder == g.folder)).cloned().collect()
    };
    if !games.is_empty() || !old.is_empty() {
        say("Looking for the app on the phone", 0.0);
        let mut app = None;
        for _ in 0..10 {
            app = phone::installed(&provider).await.ok().flatten();
            if app.is_some() {
                break;
            }
            tokio::time::sleep(Duration::from_secs(1)).await;
        }
        let app = app.ok_or_else(|| -> Failure { ("The app isn't on the phone yet. Press the button once more.".into(), String::new()) })?;
        let total: u64 = games.iter().map(|g| g.bytes).sum::<u64>().max(1);
        let mut before = 0u64;
        let begin = std::time::Instant::now();
        for game in &games {
            phone::copy_game(&provider, &app, game, |done| {
                let all = before + done;
                let spent = begin.elapsed().as_secs_f64();
                let left = if spent > 8.0 && all > 0 {
                    let secs = spent / all as f64 * (total - all.min(total)) as f64;
                    if secs < 60.0 { ", less than a minute to go".to_string() } else { format!(", about {:.0} minutes to go", (secs / 60.0).ceil()) }
                } else {
                    String::new()
                };
                say(&format!("Copying {}{left}", game.title), all as f32 / total as f32);
                !stop.load(Ordering::Relaxed)
            })
            .await
            .map_err(|e| -> Failure { (e, String::new()) })?;
            before += game.bytes;
        }
        for game in &old {
            say(&format!("Checking {} for missing files", game.title), 0.0);
            let added = phone::mend(&provider, &app, game, |done, all| {
                say(&format!("Adding missing files to {}", game.title), done as f32 / all.max(1) as f32);
                !stop.load(Ordering::Relaxed)
            })
            .await
            .map_err(|e| -> Failure { (if install { format!("The app is on the phone and works. {e}") } else { e }, String::new()) })?;
            state.lock().unwrap().added += added;
        }
    }
    Ok(())
}

/// The app: a newer one beside this program wins over the one inside it.
fn the_app() -> Result<PathBuf, String> {
    if let Ok(me) = std::env::current_exe() {
        let beside = me.with_file_name("Wasteland Duo.ipa");
        if beside.is_file() {
            return Ok(beside);
        }
    }
    if IPA.len() < 1000 {
        return Err("This copy of the installer was built without the app in it. Put \"Wasteland Duo.ipa\" beside it.".into());
    }
    let path = std::env::temp_dir().join("Wasteland Duo.ipa");
    std::fs::write(&path, IPA).map_err(|e| format!("Can't write to the temporary folder: {e}"))?;
    Ok(path)
}

/// Ticks what isn't on the phone yet. Of one game with and without mods, only
/// the first in the list, which is the modded one.
fn choose(games: &mut [(Game, bool)], link: &Link) {
    let there: &[String] = if let Link::Ready(p) = link { &p.games } else { &[] };
    let mut titles: Vec<String> = games.iter().filter(|(g, _)| there.contains(&g.folder)).map(|(g, _)| g.title.clone()).collect();
    for (game, on) in games.iter_mut() {
        *on = !there.contains(&game.folder) && !titles.contains(&game.title);
        titles.push(game.title.clone());
    }
}

/// Pretend phones for pictures of this window: DUO_DEMO=none|locked|new|renew
fn demo() -> Option<Link> {
    let which = std::env::var("DUO_DEMO").ok()?;
    let phone = Phone { udid: "demo".into(), name: "iPhone Duo".into(), ios: "27.2".into(), developer_mode: which == "renew", ..Default::default() };
    Some(match which.as_str() {
        "driver" => Link::NoDriver,
        "none" => Link::NoPhone,
        "locked" => Link::NotTrusted,
        "renew" => Link::Ready(Phone { app: Some(phone::APP.into()), games: vec!["Fallout Fixt".into()], ..phone }),
        _ => Link::Ready(phone),
    })
}

fn look(ctx: &egui::Context) {
    let mut fonts = egui::FontDefinitions::default();
    fonts.font_data.insert("head".into(), Arc::new(egui::FontData::from_static(include_bytes!("../Oswald-SemiBold.ttf"))));
    fonts.families.insert(egui::FontFamily::Name("head".into()), vec!["head".into(), "Ubuntu-Light".into()]);
    ctx.set_fonts(fonts);
    ctx.set_theme(egui::Theme::Dark);
    ctx.global_style_mut(|style| {
        for (kind, size) in [(egui::TextStyle::Body, 15.0), (egui::TextStyle::Button, 15.0), (egui::TextStyle::Small, 12.5)] {
            if let Some(font) = style.text_styles.get_mut(&kind) {
                font.size = size;
            }
        }
        style.spacing.item_spacing = vec2(10.0, 8.0);
        style.spacing.button_padding = vec2(14.0, 7.0);
        let v = &mut style.visuals;
        v.panel_fill = BACK;
        v.window_fill = CARD;
        v.window_stroke = Stroke::new(1.0, LINE);
        v.extreme_bg_color = Color32::from_rgb(18, 16, 13);
        v.override_text_color = Some(TEXT);
        v.selection.bg_fill = Color32::from_rgb(150, 105, 30);
        v.hyperlink_color = AMBER;
        v.widgets.inactive.weak_bg_fill = Color32::from_rgb(58, 52, 40);
        v.widgets.inactive.bg_fill = Color32::from_rgb(58, 52, 40);
        v.widgets.inactive.bg_stroke = Stroke::new(1.0, LINE);
        v.widgets.hovered.weak_bg_fill = Color32::from_rgb(78, 69, 50);
        for w in [&mut v.widgets.inactive, &mut v.widgets.hovered, &mut v.widgets.active] {
            w.corner_radius = CornerRadius::same(7);
        }
    });
}

fn head(words: &str, size: f32) -> RichText {
    RichText::new(words).family(egui::FontFamily::Name("head".into())).size(size).color(AMBER)
}

fn card(ui: &mut egui::Ui, number: &str, title: &str, done: bool, inside: impl FnOnce(&mut egui::Ui)) {
    egui::Frame::new().fill(CARD).stroke(Stroke::new(1.0, LINE)).corner_radius(10).inner_margin(Margin::same(16)).show(ui, |ui| {
        ui.set_width(ui.available_width());
        ui.horizontal(|ui| {
            let (spot, _) = ui.allocate_exact_size(vec2(28.0, 28.0), egui::Sense::hover());
            let painter = ui.painter();
            painter.circle_filled(spot.center(), 14.0, if done { GREEN } else { AMBER });
            if done {
                let c = spot.center();
                painter.line(vec![c + vec2(-6.0, 0.0), c + vec2(-2.0, 5.0), c + vec2(6.0, -5.0)], Stroke::new(3.0, BACK));
            } else {
                painter.text(spot.center(), egui::Align2::CENTER_CENTER, number, egui::FontId::new(17.0, egui::FontFamily::Name("head".into())), BACK);
            }
            ui.label(head(title, 20.0));
        });
        ui.add_space(2.0);
        inside(ui);
    });
    ui.add_space(4.0);
}

fn big(ui: &mut egui::Ui, words: &str, on: bool) -> bool {
    let text = RichText::new(words).family(egui::FontFamily::Name("head".into())).size(21.0).color(if on { BACK } else { SOFT });
    let button = egui::Button::new(text).fill(if on { AMBER } else { CARD }).min_size(vec2(ui.available_width(), 52.0));
    ui.add_enabled(on, button).clicked()
}

fn soft(words: impl Into<String>) -> RichText {
    RichText::new(words).color(SOFT).size(13.5)
}

impl eframe::App for App {
    fn ui(&mut self, ui: &mut egui::Ui, _frame: &mut eframe::Frame) {
        let ctx = ui.ctx().clone();
        let shared = self.shared.clone();
        let mut s = shared.lock().unwrap();
        let mut go: Option<(Phone, bool, Vec<Game>)> = None;
        let mut add = false;

        egui::Panel::bottom("go").frame(egui::Frame::new().fill(BACK).inner_margin(Margin::symmetric(22, 14))).show(ui, |ui| {
            self.bottom(ui, &mut s, &mut go);
        });
        egui::CentralPanel::default().frame(egui::Frame::new().fill(BACK).inner_margin(Margin::symmetric(22, 16))).show(ui, |ui| {
            egui::ScrollArea::vertical().auto_shrink([false, false]).show(ui, |ui| {
                ui.label(head("WASTELAND DUO", 30.0));
                if let Some(first) = s.finished {
                    finished(ui, &mut s, first);
                    return;
                }
                ui.label(soft("Puts Fallout on your iPhone, from the games you own on this PC."));
                ui.add_space(6.0);
                ui.add_enabled_ui(s.work.is_none(), |ui| {
                    phone_card(ui, &s);
                    self.account_card(ui, &mut s);
                    add = games_card(ui, &mut s);
                });
            });
        });
        self.questions(&ctx, &mut s);
        drop(s);

        if add {
            self.add_folder(&ctx);
        }
        if let Some((phone, install, games)) = go {
            self.start(&ctx, phone, install, games);
        }
    }
}

fn phone_card(ui: &mut egui::Ui, s: &Shared) {
    let ready = matches!(s.link, Link::Ready(_));
    card(ui, "1", "Your iPhone", ready, |ui| match &s.link {
        Link::Looking => {
            ui.label("Looking for it...");
        }
        Link::NoDriver => {
            ui.label("Windows needs Apple's free \"Apple Devices\" app to talk to an iPhone. Install it, open it once, and leave this window open.");
            if ui.button("Get Apple Devices from the Microsoft Store").clicked() {
                let _ = open::that("ms-windows-store://pdp/?ProductId=9NP83LWLPZ9K");
            }
        }
        Link::NoPhone => {
            ui.label("Plug your iPhone into this PC with its cable.");
        }
        Link::NotTrusted => {
            ui.label("Found it. Now unlock the iPhone and tap Trust when it asks about this computer.");
        }
        Link::Ready(p) => {
            ui.label(format!("{} is connected.", p.name));
            if p.app.is_some() {
                let words = match s.kept.ends.get(&p.udid).map(|e| e - now()) {
                    Some(left) if left <= 0 => RichText::new("The app has run out. Renew it to play on. Your games and saves are still there.").color(RED),
                    Some(left) if left < 86400 => RichText::new("The app is on it and runs out today.").color(RED),
                    Some(left) => soft(format!("The app is on it and starts for {} more days.", left / 86400)),
                    None => soft("The app is on it."),
                };
                ui.label(words);
            }
        }
    });
}

fn games_card(ui: &mut egui::Ui, s: &mut Shared) -> bool {
    let there = if let Link::Ready(p) = &s.link { p.games.clone() } else { vec![] };
    let done = !s.games.is_empty() && !s.games.iter().any(|(_, on)| *on) && !there.is_empty();
    let mut add = false;
    card(ui, "3", "Your games", done, |ui| {
        if s.searching {
            ui.horizontal(|ui| {
                ui.spinner();
                ui.label("Looking for Fallout on this PC...");
            });
            return;
        }
        if s.games.is_empty() {
            ui.label("No Fallout game found on this PC yet. Pick the folder it is in.");
        }
        for (game, on) in &mut s.games {
            ui.horizontal(|ui| {
                ui.add(egui::Checkbox::without_text(on));
                ui.vertical(|ui| {
                    ui.spacing_mut().item_spacing.y = 1.0;
                    ui.horizontal(|ui| {
                        ui.label(RichText::new(&game.title).strong().size(16.0));
                        ui.label(soft(&game.note));
                        if there.contains(&game.folder) {
                            ui.label(RichText::new("on the iPhone").color(GREEN).size(13.5));
                        }
                    });
                    let words = format!("{:.1} GB", game.bytes as f64 / 1e9);
                    ui.label(soft(words)).on_hover_text(game.path.display().to_string());
                });
            });
        }
        add = ui.button("Add a game folder").clicked();
    });
    add
}

fn finished(ui: &mut egui::Ui, s: &mut Shared, installed: bool) {
    ui.add_space(10.0);
    let developer = matches!(&s.link, Link::Ready(p) if p.developer_mode);
    let udid = if let Link::Ready(p) = &s.link { p.udid.clone() } else { String::new() };
    card(ui, "", "All done", true, |ui| {
        ui.label(if installed { "The app is on your iPhone. It starts for 7 days with a free Apple account. After that, plug the phone in, open this program and press Renew. Your games and saves stay on the phone." } else { "The games are on your iPhone. Open Wasteland Duo and pick one." });
        if s.added > 0 {
            ui.label(format!("{} missing files, such as music, were added to the games on your iPhone.", s.added));
        }
    });
    if !installed {
        return;
    }
    ui.label(head("The first time, the iPhone asks for two things", 19.0));
    ui.add_space(2.0);
    card(ui, "1", "Turn on Developer Mode", developer, |ui| {
        if developer {
            ui.label("It is already on.");
            return;
        }
        ui.label("On the iPhone, open Settings, then Privacy & Security, and scroll down to Developer Mode. Turn it on. The phone restarts and asks once more: tap Turn On.");
        if ui.button("I don't see that switch").clicked() {
            std::thread::spawn(move || {
                if let Ok(rt) = tokio::runtime::Builder::new_current_thread().enable_all().build() {
                    let _ = rt.block_on(phone::show_developer_switch(&udid));
                }
            });
        }
        ui.label(soft("If the switch is missing, press the button and look again."));
    });
    card(ui, "2", "Trust yourself as the maker", false, |ui| {
        ui.label("On the iPhone, open Settings, then General, then VPN & Device Management. Tap your Apple account under Developer App, then tap Trust.");
    });
    ui.label(soft("Then open Wasteland Duo on the iPhone, unfold it and pick a game."));
}

impl App {
    fn account_card(&mut self, ui: &mut egui::Ui, s: &mut Shared) {
        let filled = s.kept.email.contains('@') && !self.password.is_empty();
        card(ui, "2", "Your Apple account", filled, |ui| {
            ui.label(soft("Apple only lets an app onto an iPhone when an Apple account signs it. A free account is enough. Your password goes to Apple and to nobody else."));
            egui::Grid::new("account").num_columns(2).spacing([12.0, 8.0]).show(ui, |ui| {
                ui.label("Email");
                ui.add(egui::TextEdit::singleline(&mut s.kept.email).desired_width(340.0).margin(vec2(9.0, 7.0)));
                ui.end_row();
                ui.label("Password");
                ui.add(egui::TextEdit::singleline(&mut self.password).password(true).desired_width(340.0).margin(vec2(9.0, 7.0)));
                ui.end_row();
            });
            ui.checkbox(&mut s.kept.remember, "Remember it on this PC, so that renewing takes one press");
        });
    }

    fn bottom(&mut self, ui: &mut egui::Ui, s: &mut Shared, go: &mut Option<(Phone, bool, Vec<Game>)>) {
        if let Some((words, part)) = s.work.clone() {
            ui.label(&words);
            ui.add(egui::ProgressBar::new(part).fill(AMBER).desired_height(16.0).corner_radius(8));
            ui.horizontal(|ui| {
                ui.label(soft("Keep the iPhone plugged in and unlocked."));
                ui.with_layout(Layout::right_to_left(Align::Center), |ui| {
                    if words.starts_with("Copying") && ui.button("Stop").clicked() {
                        self.stop.store(true, Ordering::Relaxed);
                    }
                });
            });
            return;
        }
        if s.finished.is_some() {
            if big(ui, "BACK TO THE START", true) {
                s.finished = None;
                let link = s.link.clone();
                choose(&mut s.games, &link);
            }
            return;
        }
        if let Some((plain, detail)) = &s.error {
            ui.label(RichText::new(plain).color(RED));
            if !detail.is_empty() {
                egui::CollapsingHeader::new(soft("Details")).show(ui, |ui| {
                    egui::ScrollArea::vertical().max_height(110.0).show(ui, |ui| ui.label(RichText::new(detail).monospace().size(11.0)));
                    if ui.button("Copy the details").clicked() {
                        ui.ctx().copy_text(detail.clone());
                    }
                });
            }
        }
        let picked: Vec<Game> = s.games.iter().filter(|(_, on)| *on).map(|(g, _)| g.clone()).collect();
        let account = s.kept.email.contains('@') && !self.password.is_empty();
        let games = match picked.len() {
            0 => String::new(),
            1 => picked[0].title.to_uppercase(),
            n => format!("{n} GAMES"),
        };
        let Link::Ready(phone) = &s.link else {
            big(ui, "CONNECT YOUR IPHONE FIRST", false);
            return;
        };
        if phone.app.is_none() {
            let words = if picked.is_empty() { "PUT THE APP ON MY IPHONE".to_string() } else { format!("PUT {games} ON MY IPHONE") };
            if big(ui, if account { &words } else { "FILL IN YOUR APPLE ACCOUNT" }, account) {
                *go = Some((phone.clone(), true, picked));
            }
            return;
        }
        // The app is there. With games to copy and days left, copying is enough.
        let left = s.kept.ends.get(&phone.udid).map(|e| e - now()).unwrap_or(0);
        if !picked.is_empty() && left > 86400 {
            if big(ui, &format!("COPY {games} TO MY IPHONE"), true) {
                *go = Some((phone.clone(), false, picked.clone()));
            }
            ui.vertical_centered(|ui| {
                if account && ui.link("Renew the app as well").clicked() {
                    *go = Some((phone.clone(), true, picked));
                }
            });
            return;
        }
        let words = if picked.is_empty() { "RENEW FOR 7 MORE DAYS".to_string() } else { format!("RENEW AND COPY {games}") };
        if big(ui, if account { &words } else { "FILL IN YOUR APPLE ACCOUNT" }, account) {
            *go = Some((phone.clone(), true, picked));
        }
    }

    fn questions(&mut self, ctx: &egui::Context, s: &mut Shared) {
        let mut code: Option<TwoFactorCallbackResponse> = None;
        let mut certificates: Option<Option<Vec<String>>> = None;
        let window = |title: &str| egui::Window::new(title.to_string()).collapsible(false).resizable(false).anchor(egui::Align2::CENTER_CENTER, vec2(0.0, 0.0)).frame(egui::Frame::window(&ctx.global_style()).inner_margin(20));
        match &s.question {
            None => return,
            Some(Question::Code { params, .. }) => {
                window("Apple's code").show(ctx, |ui| {
                    ui.set_width(400.0);
                    if let Some(e) = &params.last_error {
                        ui.label(RichText::new(e).color(RED));
                    }
                    let chosen = params.numbers.iter().find(|n| Some(n.id) == params.selected_number_id);
                    if params.unknown {
                        ui.label("Choose how Apple should send you the code.");
                    } else {
                        ui.label(match chosen.filter(|_| params.sms) {
                            Some(n) => format!("Type the 6 digits Apple texted to {}.", n.number_with_dial_code),
                            None => "Your iPhone shows a message about a sign-in. Tap Allow there, then type the 6 digits here.".into(),
                        });
                        let field = ui.add(egui::TextEdit::singleline(&mut self.code).font(egui::FontId::proportional(26.0)).desired_width(180.0).char_limit(6));
                        self.code.retain(|c| c.is_ascii_digit());
                        if self.code.is_empty() {
                            field.request_focus();
                        }
                        let ready = self.code.len() == 6;
                        if ui.add_enabled(ready, egui::Button::new("Continue")).clicked() || (ready && ui.input(|i| i.key_pressed(egui::Key::Enter))) {
                            code = Some(TwoFactorCallbackResponse::SubmitCode(self.code.clone()));
                        }
                    }
                    ui.separator();
                    ui.horizontal_wrapped(|ui| {
                        if (params.sms || params.unknown) && ui.button("Send it to my devices").clicked() {
                            code = Some(TwoFactorCallbackResponse::SendToDevices);
                        }
                        for n in &params.numbers {
                            if (!params.sms || Some(n.id) != params.selected_number_id) && ui.button(format!("Text it to {}", n.number_with_dial_code)).clicked() {
                                code = Some(TwoFactorCallbackResponse::SendSms(n.id));
                            }
                        }
                        if ui.button("Cancel").clicked() {
                            code = Some(TwoFactorCallbackResponse::Abort);
                        }
                    });
                });
            }
            Some(Question::Certificates { list, .. }) => {
                self.picked.resize(list.len(), false);
                window("Too many signing certificates").show(ctx, |ui| {
                    ui.set_width(430.0);
                    ui.label("Your Apple account already has as many signing certificates as Apple allows. One has to go to make room. Apps that were signed with it by another program stop starting until that program renews them.");
                    for (i, c) in list.iter().enumerate() {
                        ui.checkbox(&mut self.picked[i], format!("{} ({})", c.name.as_deref().unwrap_or("No name"), c.machine_name.as_deref().unwrap_or("unknown computer")));
                    }
                    ui.horizontal(|ui| {
                        if ui.add_enabled(self.picked.contains(&true), egui::Button::new("Remove and go on")).clicked() {
                            certificates = Some(Some(list.iter().zip(&self.picked).filter(|(_, on)| **on).filter_map(|(c, _)| c.serial_number.clone()).collect()));
                        }
                        if ui.button("Cancel").clicked() {
                            certificates = Some(None);
                        }
                    });
                });
            }
        }
        if let Some(response) = code
            && let Some(Question::Code { answer, .. }) = s.question.take()
        {
            self.code.clear();
            let _ = answer.send(response);
        }
        if let Some(response) = certificates
            && let Some(Question::Certificates { answer, .. }) = s.question.take()
        {
            self.picked.clear();
            let _ = answer.send(response);
        }
    }
}
