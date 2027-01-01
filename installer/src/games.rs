//! Finds the games on this PC and lists the files the phone needs.

use std::{
    collections::{HashMap, HashSet},
    fs,
    io::{Read, Seek, SeekFrom},
    path::{Path, PathBuf},
};

#[derive(Clone, Debug, PartialEq)]
pub struct Game {
    pub path: PathBuf,
    pub title: String,
    pub note: String,
    /// The folder's name on the phone.
    pub folder: String,
    pub engine: u8,
    pub order: u32,
    pub bytes: u64,
}

pub struct Item {
    pub from: PathBuf,
    /// Path inside the game's folder, with slashes.
    pub to: String,
    pub bytes: u64,
    /// Windows line endings have to go: the phone's reader keeps them.
    pub text: bool,
}

struct Known {
    word: &'static str,
    title: &'static str,
    note: &'static str,
    folder: &'static str,
    order: u32,
}

const KNOWN: &[Known] = &[
    Known { word: "resurrection", title: "Fallout 1.5: Resurrection", note: "A new story between 1 and 2", folder: "Resurrection", order: 40 },
    Known { word: "nevada", title: "Fallout: Nevada", note: "A new story", folder: "Nevada", order: 50 },
    Known { word: "sonora", title: "Fallout: Sonora", note: "A new story", folder: "Sonora", order: 60 },
    Known { word: "2207", title: "Olympus 2207", note: "A new story", folder: "Olympus 2207", order: 70 },
    Known { word: "yesterday", title: "Fallout: Yesterday", note: "A new story", folder: "Yesterday", order: 80 },
    Known { word: "mutants", title: "Mutants Rising", note: "A new story", folder: "Mutants Rising", order: 30 },
    Known { word: "fixt", title: "Fallout", note: "With Fixt, 1997", folder: "Fallout Fixt", order: 10 },
    Known { word: "restoration", title: "Fallout 2", note: "With the Restoration Project, 1998", folder: "Fallout 2 Restoration", order: 20 },
];

/// A file or folder in `dir` whose name matches, whatever the case.
fn child(dir: &Path, name: &str) -> Option<PathBuf> {
    let exact = dir.join(name);
    if exact.exists() {
        return Some(exact);
    }
    fs::read_dir(dir).ok()?.flatten().find(|e| e.file_name().to_string_lossy().eq_ignore_ascii_case(name)).map(|e| e.path())
}

/// Fallout 2's archives end with their own size; Fallout 1's do not.
fn engine_of(master: &Path) -> Option<u8> {
    let mut file = fs::File::open(master).ok()?;
    let size = file.metadata().ok()?.len();
    if size < 1_000_000 {
        return None;
    }
    file.seek(SeekFrom::End(-4)).ok()?;
    let mut last = [0u8; 4];
    file.read_exact(&mut last).ok()?;
    Some(if u32::from_le_bytes(last) as u64 == size { 2 } else { 1 })
}

/// A line of the game's own settings. Large mods name the file after themselves.
fn value_of(dir: &Path, key: &str) -> Option<String> {
    let mut files: Vec<PathBuf> = fs::read_dir(dir).ok()?.flatten().map(|e| e.path()).filter(|p| p.extension().is_some_and(|k| k.eq_ignore_ascii_case("cfg"))).collect();
    // "fallout2.cfg" may be left over from the game around the mod.
    files.sort_by_key(|p| (p.file_name().is_some_and(|n| n.to_string_lossy().to_lowercase().starts_with("fallout")), p.clone()));
    files.iter().find_map(|cfg| {
        let text = fs::read(cfg).ok()?;
        let text = String::from_utf8_lossy(&text);
        let find = |key: &str| text.lines().find_map(|l| l.split_once('=').filter(|(k, _)| k.trim().eq_ignore_ascii_case(key)).map(|(_, v)| v.trim().to_string()));
        find("master_dat")?;
        find(key)
    })
}

/// Where the game's own settings say a file or folder is. Fixt, for one, sits
/// in a folder inside the game and points at the archives beside it.
fn setting(dir: &Path, key: &str) -> Option<PathBuf> {
    let value = value_of(dir, key)?;
    let mut path = dir.to_path_buf();
    for part in value.split(['\\', '/']).filter(|p| !p.is_empty() && *p != ".") {
        if part == ".." {
            path = path.parent()?.to_path_buf();
        } else if part.contains(':') {
            return None;
        } else {
            path = child(&path, part)?;
        }
    }
    path.exists().then_some(path)
}

fn archive(dir: &Path, name: &str, key: &str) -> Option<PathBuf> {
    child(dir, name).or_else(|| setting(dir, key))
}

pub fn look_at(dir: &Path) -> Option<Game> {
    let master = archive(dir, "master.dat", "master_dat")?;
    archive(dir, "critter.dat", "critter_dat")?;
    let engine = engine_of(&master)?;

    let name = dir.file_name().map(|n| n.to_string_lossy().to_lowercase()).unwrap_or_default();
    let parent = dir.parent().and_then(|p| p.file_name()).map(|n| n.to_string_lossy().to_lowercase()).unwrap_or_default();
    let known = KNOWN.iter().find(|k| name.contains(k.word)).or_else(|| KNOWN.iter().find(|k| parent.contains(k.word)));

    let (title, note, folder, order) = match known {
        Some(k) => (k.title, k.note, k.folder, k.order),
        None if engine == 1 => ("Fallout", "The original, 1997", "Fallout", 11),
        None => ("Fallout 2", "The original, 1998", "Fallout 2", 21),
    };
    let mut game = Game {
        path: dir.to_path_buf(),
        title: title.into(),
        note: note.into(),
        folder: folder.into(),
        engine,
        order,
        bytes: 0,
    };
    let items = files(&game);
    game.bytes = items.iter().map(|i| i.bytes).sum();
    Some(game)
}

/// Looks in the usual places: Steam, GOG and folders with "Fallout" in the name.
pub fn find() -> Vec<Game> {
    let mut places: Vec<PathBuf> = Vec::new();
    if let Ok(list) = std::env::var("DUO_GAMES") {
        places.extend(std::env::split_paths(&list));
    }
    for letter in 'C'..='Z' {
        let root = PathBuf::from(format!("{letter}:\\"));
        if !root.is_dir() {
            continue;
        }
        for sub in [
            "Program Files (x86)\\Steam\\steamapps\\common",
            "Program Files\\Steam\\steamapps\\common",
            "SteamLibrary\\steamapps\\common",
            "Steam\\steamapps\\common",
            "Games\\Steam\\steamapps\\common",
            "GOG Games",
            "Program Files (x86)\\GOG Galaxy\\Games",
            "Games",
            "",
        ] {
            places.push(root.join(sub));
        }
    }
    for vdf in ["C:\\Program Files (x86)\\Steam\\steamapps\\libraryfolders.vdf", "C:\\Program Files\\Steam\\steamapps\\libraryfolders.vdf"] {
        for line in fs::read_to_string(vdf).unwrap_or_default().lines() {
            let parts: Vec<&str> = line.split('"').collect();
            if parts.len() >= 4 && parts[1] == "path" {
                places.push(PathBuf::from(parts[3].replace("\\\\", "\\")).join("steamapps").join("common"));
            }
        }
    }

    let mut seen = HashSet::new();
    let mut found: Vec<Game> = Vec::new();
    for place in places {
        for entry in fs::read_dir(&place).into_iter().flatten().flatten() {
            let name = entry.file_name().to_string_lossy().to_lowercase();
            if !["fallout", "olympus", "mutants"].iter().any(|w| name.contains(w)) || name.contains("backup") {
                continue;
            }
            search(&entry.path(), 2, &mut seen, &mut found);
        }
    }
    found.sort_by_key(|g| g.order);
    found
}

fn search(dir: &Path, depth: u32, seen: &mut HashSet<PathBuf>, found: &mut Vec<Game>) {
    if !dir.is_dir() || !seen.insert(fs::canonicalize(dir).unwrap_or_else(|_| dir.to_path_buf())) {
        return;
    }
    if let Some(game) = look_at(dir) {
        // Mods in folders inside the game: Fixt takes the plain game's place,
        // a new story comes as well.
        let mut plain = true;
        if child(dir, "master.dat").is_some() {
            for entry in fs::read_dir(dir).into_iter().flatten().flatten() {
                let inner = entry.path();
                if !inner.is_dir() || (child(&inner, "master.dat").is_none() && setting(&inner, "master_dat").is_none_or(|m| m.parent() != Some(dir))) {
                    continue;
                }
                if let Some(inner_game) = look_at(&inner) {
                    plain &= inner_game.order > 20 && inner_game.folder != game.folder;
                    if !found.iter().any(|g| g.folder == inner_game.folder) {
                        found.push(inner_game);
                    }
                }
            }
        }
        // The folder where the mods wait for the phone holds no game itself.
        if !plain || dir.file_name().is_some_and(|n| n.eq_ignore_ascii_case("iphone")) {
            return;
        }
        if !found.iter().any(|g| g.folder == game.folder) {
            found.push(game);
        }
        return;
    }
    if depth > 0 {
        for entry in fs::read_dir(dir).into_iter().flatten().flatten() {
            search(&entry.path(), depth - 1, seen, found);
        }
    }
}

const SKIP_KINDS: &[&str] = &[
    "exe", "dll", "pdb", "bat", "cmd", "lnk", "url", "ico", "pdf", "rtf", "htm", "html", "zip", "7z", "rar", "patch", "doc", "docx", "log", "bak", "vdf", "acf", "reg", "asi",
];
const SKIP_NAMES: &[&str] = &["fallout.cfg", "fallout2.cfg", "f1_res.ini", "f2_res.ini", "duo.txt", "duo.part", "cover.bmp", "ce.dat"];
const TEXT_KINDS: &[&str] = &["lst", "txt", "msg", "gam", "cfg", "ini", "sve", "bio"];

pub fn files(game: &Game) -> Vec<Item> {
    let mut items = Vec::new();
    walk(&game.path, "", game.engine, &mut items);
    // What the mod shares with the game around it.
    for (name, key) in [("master.dat", "master_dat"), ("critter.dat", "critter_dat")] {
        if child(&game.path, name).is_none() {
            if let Some(from) = setting(&game.path, key) {
                let bytes = fs::metadata(&from).map(|m| m.len()).unwrap_or(0);
                items.push(Item { from, to: name.into(), bytes, text: false });
            }
        }
    }
    // Fixt has a few tracks of its own and plays the rest from the game around it.
    for key in ["music_path1", "music_path2"] {
        let Some(music) = setting(&game.path, key) else { continue };
        let have: HashSet<String> = items
            .iter()
            .map(|i| i.to.to_lowercase())
            .filter(|t| t.contains("sound/music/"))
            .filter_map(|t| t.rsplit_once('/').map(|(_, n)| n.to_string()))
            .collect();
        let mut more = Vec::new();
        walk(&music, "data/sound/music", game.engine, &mut more);
        more.retain(|i| !have.contains(&i.to.rsplit_once('/').map(|(_, n)| n.to_lowercase()).unwrap_or_default()));
        items.extend(more);
    }
    // The phone tells DATA and data apart: one spelling for each folder.
    let mut spelling: HashMap<String, String> = HashMap::new();
    for item in &mut items {
        let parts: Vec<&str> = item.to.split('/').collect();
        let mut to = String::new();
        for part in &parts[..parts.len() - 1] {
            let next = format!("{to}{part}");
            to = spelling.entry(next.to_lowercase()).or_insert(next).clone() + "/";
        }
        item.to = to + parts[parts.len() - 1];
    }
    // Small things first, so that a wrong folder shows early.
    items.sort_by_key(|i| i.bytes);
    items
}

fn walk(dir: &Path, prefix: &str, engine: u8, items: &mut Vec<Item>) {
    for entry in fs::read_dir(dir).into_iter().flatten().flatten() {
        let path = entry.path();
        let name = entry.file_name().to_string_lossy().to_string();
        let low = name.to_lowercase();
        let to = if prefix.is_empty() { name.clone() } else { format!("{prefix}/{name}") };
        let Ok(meta) = fs::metadata(&path) else { continue };
        if meta.is_dir() {
            // Beside the archives only these folders belong to the game.
            if prefix.is_empty() && !["data", "mods", "sound", "music"].contains(&low.as_str()) {
                continue;
            }
            walk(&path, &to, engine, items);
            continue;
        }
        let kind = low.rsplit_once('.').map(|(_, k)| k).unwrap_or("");
        if SKIP_KINDS.contains(&kind) || SKIP_NAMES.contains(&low.as_str()) {
            continue;
        }
        if prefix.is_empty() && !["dat", "ini", "cfg"].contains(&kind) {
            continue;
        }
        // Saves stay on the PC: the phone starts fresh (Jeremy's choice).
        if to.to_lowercase().contains("savegame/") {
            continue;
        }
        items.push(Item { from: path, bytes: meta.len(), text: engine == 1 && TEXT_KINDS.contains(&kind), to });
    }
}

/// Every folder the files are in, in small letters, outer ones first.
pub fn folders(items: &[Item]) -> Vec<String> {
    let mut all = std::collections::BTreeSet::new();
    for item in items {
        let low = item.to.to_lowercase();
        for (at, _) in low.match_indices('/') {
            all.insert(low[..at].to_string());
        }
    }
    all.into_iter().collect()
}

/// The files that aren't in `there`, whose keys are paths in small letters.
pub fn lacking<'a>(items: &'a [Item], there: &std::collections::HashMap<String, String>) -> Vec<&'a Item> {
    items.iter().filter(|i| !there.contains_key(&i.to.to_lowercase())).collect()
}

/// A file of a few letters where the PC has the real one: a stand-in that the
/// makers' download holds in its place.
pub fn stand_in(on_phone: u64, item: &Item) -> bool {
    !item.text && on_phone < 200 && item.bytes > 10_000
}

/// The file's bytes as the phone wants them.
pub fn without_returns(data: Vec<u8>) -> Vec<u8> {
    let mut out = Vec::with_capacity(data.len());
    let mut it = data.iter().peekable();
    while let Some(&b) = it.next() {
        if b == b'\r' && it.peek() == Some(&&b'\n') {
            continue;
        }
        out.push(b);
    }
    out
}

pub fn card(game: &Game) -> String {
    let mut card = format!("{}\n{}\n{}\n{}\n", game.title, game.engine, game.note, game.order);
    for key in ["master_patches", "critter_patches"] {
        if let Some(value) = value_of(&game.path, key).filter(|v| !v.is_empty() && !v.eq_ignore_ascii_case("data") && !v.contains([':', '\\', '/'])) {
            card += &format!("{key}={value}\n");
        }
    }
    card
}

#[cfg(test)]
mod tests {
    use super::*;

    #[test]
    fn finds_what_is_lacking() {
        let item = |to: &str| Item { from: PathBuf::new(), to: to.into(), bytes: 1, text: false };
        let items = [item("master.dat"), item("DATA/SOUND/MUSIC/03WRLDMP.ACM"), item("DATA/SOUND/MUSIC/06VAULT.ACM"), item("DATA/a.lst")];
        assert_eq!(folders(&items), ["data", "data/sound", "data/sound/music"]);
        let there = ["master.dat", "data", "data/a.lst", "data/sound", "data/sound/music", "data/sound/music/06vault.acm"];
        let there = there.iter().map(|n| (n.to_string(), n.to_string())).collect();
        let found: Vec<_> = lacking(&items, &there).iter().map(|i| i.to.as_str()).collect();
        assert_eq!(found, ["DATA/SOUND/MUSIC/03WRLDMP.ACM"]);
    }

    #[test]
    fn knows_a_stand_in() {
        let item = |bytes| Item { from: PathBuf::new(), to: "data/art/cuts/TITLE.MVE".into(), bytes, text: false };
        assert!(stand_in(134, &item(180_537_793)));
        assert!(!stand_in(134, &item(134)));
        assert!(!stand_in(180_537_793, &item(180_537_793)));
    }

    #[test]
    fn returns_go() {
        assert_eq!(without_returns(b"a\r\nb\rc\n".to_vec()), b"a\nb\rc\n");
    }

    #[test]
    fn tells_games_apart_and_skips_programs() {
        let root = std::env::temp_dir().join(format!("duo-test-{}", std::process::id()));
        let one = root.join("Fallout 1 - Fixt").join("Fallout Fixt");
        let two = root.join("Fallout 2 - Restoration Project");
        for d in [&one, &two] {
            fs::create_dir_all(d.join("DATA").join("SAVEGAME").join("SLOT01")).unwrap();
            fs::create_dir_all(d.join("Extras")).unwrap();
            fs::write(d.join("Extras").join("x.dat"), b"no").unwrap();
            fs::write(d.join("CRITTER.DAT"), b"x").unwrap();
            fs::write(d.join("fallout.exe"), b"no").unwrap();
            fs::write(d.join("DATA").join("SAVEGAME").join("SLOT01").join("SAVE.DAT"), b"s").unwrap();
            fs::write(d.join("DATA").join("a.lst"), b"a\r\n").unwrap();
        }
        let mut master = vec![0u8; 1_000_100];
        fs::write(one.join("MASTER.DAT"), &master).unwrap();
        let n = master.len();
        master[n - 4..].copy_from_slice(&(n as u32).to_le_bytes());
        fs::write(two.join("master.dat"), &master).unwrap();

        let a = look_at(&one).unwrap();
        let b = look_at(&two).unwrap();
        assert_eq!((a.engine, a.folder.as_str()), (1, "Fallout Fixt"));
        assert_eq!((b.engine, b.folder.as_str()), (2, "Fallout 2 Restoration"));
        let names: Vec<String> = files(&a).into_iter().map(|i| i.to).collect();
        assert_eq!(names.len(), 3, "{names:?}");
        assert!(files(&a).iter().any(|i| i.text));
        assert!(!files(&b).iter().any(|i| i.text));

        // Fixt as its installer leaves it: inside the game, without archives.
        let outer = root.join("Fallout 1 - Fixt");
        for name in ["MASTER.DAT", "CRITTER.DAT"] {
            fs::rename(one.join(name), outer.join(name)).unwrap();
        }
        fs::create_dir_all(outer.join("DATA").join("SOUND").join("MUSIC")).unwrap();
        fs::write(outer.join("DATA").join("SOUND").join("MUSIC").join("01HUB.ACM"), b"m").unwrap();
        fs::write(outer.join("DATA").join("SOUND").join("MUSIC").join("02MSTRLR.ACM"), b"m").unwrap();
        fs::write(outer.join("DATA").join("plain.txt"), b"no").unwrap();
        fs::create_dir_all(one.join("DATA").join("SOUND").join("MUSIC")).unwrap();
        fs::write(one.join("DATA").join("SOUND").join("MUSIC").join("02mstrlr.acm"), b"own").unwrap();
        fs::write(one.join("fallout.cfg"), "[sound]\r\nmusic_path1=..\\data\\sound\\music\\\r\n[system]\r\nmaster_dat=..\\master.dat\r\ncritter_dat=..\\critter.dat\r\n").unwrap();
        let mut names: Vec<String> = files(&look_at(&one).unwrap()).into_iter().map(|i| i.to).collect();
        names.sort();
        assert_eq!(names, ["DATA/SOUND/MUSIC/01HUB.ACM", "DATA/SOUND/MUSIC/02mstrlr.acm", "DATA/a.lst", "critter.dat", "master.dat"]);

        fs::write(one.join("mod.cfg"), "[system]\r\nmaster_dat=..\\master.dat\r\ncritter_patches=mod_critter.dat\r\n").unwrap();
        assert_eq!(card(&a), "Fallout\n1\nWith Fixt, 1997\n10\ncritter_patches=mod_critter.dat\n");

        // The mods made ready for the phone, beside the archives they share.
        let ready = root.join("Fallout Mods").join("iPhone");
        fs::create_dir_all(ready.join("Nevada")).unwrap();
        fs::create_dir_all(ready.join("Sonora")).unwrap();
        for d in [&ready, &ready.join("Sonora")] {
            fs::write(d.join("master.dat"), &master).unwrap();
            fs::write(d.join("critter.dat"), b"x").unwrap();
        }
        fs::write(ready.join("Nevada").join("mod.cfg"), "[system]\r\nmaster_dat=..\\master.dat\r\ncritter_dat=..\\critter.dat\r\n").unwrap();

        let mut seen = HashSet::new();
        let mut found = Vec::new();
        for e in fs::read_dir(&root).unwrap().flatten() {
            search(&e.path(), 2, &mut seen, &mut found);
        }
        let mut names: Vec<&str> = found.iter().map(|g| g.folder.as_str()).collect();
        names.sort();
        assert_eq!(names, ["Fallout 2 Restoration", "Fallout Fixt", "Nevada", "Sonora"]);
        assert!(found.iter().any(|g| g.path == one));
        fs::remove_dir_all(root).unwrap();
    }
}
