//! Talking to the iPhone over the cable.

use crate::games::{self, Game};
use idevice::{
    IdeviceError, IdeviceService,
    afc::{AfcClient, opcode::AfcFopenMode},
    amfi::AmfiClient,
    house_arrest::HouseArrestClient,
    installation_proxy::InstallationProxyClient,
    lockdown::LockdownClient,
    provider::{IdeviceProvider, UsbmuxdProvider},
    usbmuxd::{Connection, UsbmuxdAddr, UsbmuxdConnection},
};
use std::{
    collections::{HashMap, HashSet},
    time::Duration,
};

pub const APP: &str = "io.github.m8es.wastelandduo";

#[derive(Clone, Debug, Default, PartialEq)]
pub enum Link {
    #[default]
    Looking,
    /// Apple's own driver is missing.
    NoDriver,
    NoPhone,
    /// Plugged in, but locked or not trusted yet.
    NotTrusted,
    Ready(Phone),
}

#[derive(Clone, Debug, Default, PartialEq)]
pub struct Phone {
    pub udid: String,
    pub name: String,
    pub model: String,
    pub ios: String,
    pub developer_mode: bool,
    /// The app's full name on this phone, once it is installed.
    pub app: Option<String>,
    /// Folders of complete games.
    pub games: Vec<String>,
}

pub async fn provider(udid: Option<&str>) -> Result<Option<(UsbmuxdProvider, String)>, IdeviceError> {
    let mut mux = UsbmuxdConnection::default().await?;
    let mut devices = mux.get_devices().await?;
    devices.retain(|d| matches!(d.connection_type, Connection::Usb) && udid.is_none_or(|u| u == d.udid));
    Ok(devices.first().map(|d| (d.to_provider(UsbmuxdAddr::from_env_var().unwrap_or_default(), "wasteland-duo"), d.udid.clone())))
}

async fn in_time<T>(work: impl Future<Output = Result<T, IdeviceError>>) -> Result<T, IdeviceError> {
    tokio::time::timeout(Duration::from_secs(8), work).await.unwrap_or(Err(IdeviceError::Timeout))
}

pub async fn look() -> Link {
    let (provider, udid) = match in_time(provider(None)).await {
        Err(_) => return Link::NoDriver,
        Ok(None) => return Link::NoPhone,
        Ok(Some(p)) => p,
    };
    match in_time(read(&provider, udid)).await {
        Ok(phone) => Link::Ready(phone),
        Err(e) => {
            tracing::info!("phone not readable yet: {e:?}");
            Link::NotTrusted
        }
    }
}

async fn read(provider: &UsbmuxdProvider, udid: String) -> Result<Phone, IdeviceError> {
    let pairing = provider.get_pairing_file().await?;
    let mut lockdown = LockdownClient::connect(provider).await?;
    lockdown.start_session(&pairing).await?;
    let mut text = async |key: &str| lockdown.get_value(Some(key), None).await.ok().and_then(|v| v.as_string().map(str::to_string)).unwrap_or_default();
    let mut phone = Phone { udid, name: text("DeviceName").await, model: text("ProductType").await, ios: text("ProductVersion").await, ..Default::default() };
    phone.developer_mode = lockdown
        .get_value(Some("DeveloperModeStatus"), Some("com.apple.security.mac.amfi"))
        .await
        .ok()
        .and_then(|v| v.as_boolean())
        .unwrap_or(false);
    phone.app = installed(provider).await?;
    if let Some(app) = &phone.app
        && let Ok(mut afc) = documents(provider, app).await
    {
        phone.games = complete_games(&mut afc).await;
    }
    Ok(phone)
}

pub async fn installed(provider: &dyn IdeviceProvider) -> Result<Option<String>, IdeviceError> {
    let apps = InstallationProxyClient::connect(provider).await?.get_apps(Some("User"), None).await?;
    Ok(apps.into_keys().find(|id| id == APP || id.starts_with(&format!("{APP}."))))
}

async fn documents(provider: &dyn IdeviceProvider, app: &str) -> Result<AfcClient, IdeviceError> {
    HouseArrestClient::connect(provider).await?.vend_documents(app).await
}

async fn names(afc: &mut AfcClient, dir: &str) -> Vec<String> {
    let mut list = afc.list_dir(dir).await.unwrap_or_default();
    list.retain(|n| n != "." && n != "..");
    list
}

async fn complete_games(afc: &mut AfcClient) -> Vec<String> {
    let mut found = Vec::new();
    for folder in names(afc, "/Documents").await {
        let inside = names(afc, &format!("/Documents/{folder}")).await;
        if inside.iter().any(|n| n == "duo.txt") && !inside.iter().any(|n| n == "duo.part") {
            found.push(folder);
        }
    }
    found
}

/// Makes the Developer Mode switch appear in the phone's settings.
pub async fn show_developer_switch(udid: &str) -> Result<(), IdeviceError> {
    if let Some((provider, _)) = provider(Some(udid)).await? {
        AmfiClient::connect(&provider).await?.reveal_developer_mode_option_in_ui().await?;
    }
    Ok(())
}

async fn put(afc: &mut AfcClient, path: &str, data: &[u8], mut done: impl FnMut(u64)) -> Result<(), IdeviceError> {
    let mut file = afc.open(path, AfcFopenMode::WrOnly).await?;
    for chunk in data.chunks(1 << 20) {
        file.write_entire(chunk).await?;
        done(chunk.len() as u64);
    }
    file.close().await
}

/// Copies one game. `tell` gets the bytes done so far and says whether to go on.
pub async fn copy_game(provider: &dyn IdeviceProvider, app: &str, game: &Game, tell: impl Fn(u64) -> bool) -> Result<(), String> {
    let say = |e: IdeviceError| format!("The phone stopped answering while {} was copied ({e}).", game.title);
    let mut afc = documents(provider, app).await.map_err(say)?;
    let base = format!("/Documents/{}", game.folder);
    let items = games::files(game);

    // Room for it?
    if let Ok(info) = afc.get_device_info().await
        && (info.free_bytes as u64) < game.bytes + 200_000_000
    {
        return Err(format!("The phone has too little free space for {}: it needs {:.1} GB.", game.title, game.bytes as f64 / 1e9));
    }

    let before: HashSet<String> = names(&mut afc, "/Documents").await.into_iter().collect();
    let known = before.contains(&game.folder);
    afc.mk_dir(base.as_str()).await.map_err(say)?;
    put(&mut afc, &format!("{base}/duo.part"), b"copying\n", |_| {}).await.map_err(say)?;

    let mut made: HashSet<String> = HashSet::new();
    let mut there: HashSet<String> = HashSet::new();
    if known {
        there.extend(names(&mut afc, &base).await.into_iter().map(|n| format!("{base}/{n}")));
    }
    let mut done = 0u64;
    for item in items {
        let target = format!("{base}/{}", item.to);
        let dir = target.rsplit_once('/').map(|(d, _)| d.to_string()).unwrap_or_default();
        if made.insert(dir.clone()) {
            let mut at = base.clone();
            for part in dir[base.len()..].split('/').filter(|p| !p.is_empty()) {
                at = format!("{at}/{part}");
                afc.mk_dir(at.as_str()).await.map_err(say)?;
                made.insert(at.clone());
                // Only an earlier copy can have left files here.
                if known {
                    for name in names(&mut afc, &at).await {
                        there.insert(format!("{at}/{name}"));
                    }
                }
            }
        }
        if !tell(done) {
            return Err("Stopped. The next try goes on where this one ended.".into());
        }
        if there.contains(&target) {
            let same = !item.text && afc.get_file_info(target.as_str()).await.is_ok_and(|i| i.size as u64 == item.bytes);
            if same {
                done += item.bytes;
                continue;
            }
        }
        if item.bytes > 64 << 20 {
            // The big archives go through in pieces.
            use std::io::Read;
            let mut from = std::fs::File::open(&item.from).map_err(|e| format!("Can't read {}: {e}", item.from.display()))?;
            let mut file = afc.open(target.as_str(), AfcFopenMode::WrOnly).await.map_err(say)?;
            let mut piece = vec![0u8; 4 << 20];
            loop {
                let n = from.read(&mut piece).map_err(|e| format!("Can't read {}: {e}", item.from.display()))?;
                if n == 0 {
                    break;
                }
                file.write_entire(&piece[..n]).await.map_err(say)?;
                done += n as u64;
                if !tell(done) {
                    let _ = file.close().await;
                    return Err("Stopped. The next try goes on where this one ended.".into());
                }
            }
            file.close().await.map_err(say)?;
        } else {
            let mut data = std::fs::read(&item.from).map_err(|e| format!("Can't read {}: {e}", item.from.display()))?;
            if item.text {
                data = games::without_returns(data);
            }
            put(&mut afc, &target, &data, |_| {}).await.map_err(say)?;
            done += item.bytes;
        }
    }

    put(&mut afc, &format!("{base}/duo.txt"), games::card(game).as_bytes(), |_| {}).await.map_err(say)?;
    afc.remove(format!("{base}/duo.part")).await.map_err(say)?;
    tell(done);
    Ok(())
}

/// Adds the files that a game on the phone doesn't have yet: earlier versions
/// of this program left some out, such as the music a mod shares with the game
/// around it. Nothing that is there is changed. Says how many were added.
pub async fn mend(provider: &dyn IdeviceProvider, app: &str, game: &Game, tell: impl Fn(u64, u64) -> bool) -> Result<usize, String> {
    let say = |e: IdeviceError| format!("The phone stopped answering while {} was checked ({e}).", game.title);
    let mut afc = documents(provider, app).await.map_err(say)?;
    let base = format!("/Documents/{}", game.folder);
    let items = games::files(game);

    // What is there, looked at once per folder, in the phone's own spelling.
    let mut there: HashMap<String, String> = HashMap::new();
    // One folder can be there twice, as data and DATA.
    let mut spellings: HashMap<String, Vec<String>> = HashMap::new();
    for name in afc.list_dir(base.as_str()).await.map_err(say)? {
        spellings.entry(name.to_lowercase()).or_default().push(name.clone());
        there.insert(name.to_lowercase(), name);
    }
    if !there.contains_key("duo.txt") || there.contains_key("duo.part") {
        return Ok(0);
    }
    for dir in games::folders(&items) {
        for real in spellings.get(&dir).cloned().unwrap_or_default() {
            for name in afc.list_dir(format!("{base}/{real}")).await.map_err(say)? {
                let (low, name) = (format!("{dir}/{}", name.to_lowercase()), format!("{real}/{name}"));
                spellings.entry(low.clone()).or_default().push(name.clone());
                there.insert(low, name);
            }
        }
    }

    let mut lacking = games::lacking(&items, &there);
    // Only films and sounds are ever such stand-ins; asking for each size is slow.
    for item in items.iter().filter(|i| [".mve", ".mp3", ".wav"].iter().any(|end| i.to.to_lowercase().ends_with(end))) {
        if let Some(real) = there.get(&item.to.to_lowercase())
            && let Ok(info) = afc.get_file_info(format!("{base}/{real}")).await
            && games::stand_in(info.size as u64, item)
        {
            lacking.push(item);
        }
    }
    let total: u64 = lacking.iter().map(|i| i.bytes).sum();
    if lacking.is_empty() {
        return Ok(0);
    }
    if let Ok(info) = afc.get_device_info().await
        && (info.free_bytes as u64) < total + 200_000_000
    {
        return Err(format!("The phone has too little free space for the files that {} lacks: {:.0} MB.", game.title, total as f64 / 1e6));
    }
    let half = format!("{base}/duo.new");
    let (mut done, mut added) = (0u64, 0);
    for item in lacking {
        if !tell(done, total) {
            return Err("Stopped. The next try goes on where this one ended.".into());
        }
        let (dir, name) = item.to.rsplit_once('/').unwrap_or(("", &item.to));
        let (mut low, mut real) = (String::new(), String::new());
        for part in dir.split('/').filter(|p| !p.is_empty()) {
            let slash = if low.is_empty() { "" } else { "/" };
            low = format!("{low}{slash}{}", part.to_lowercase());
            real = match there.get(&low) {
                Some(known) => known.clone(),
                None => {
                    let new = format!("{real}{slash}{part}");
                    afc.mk_dir(format!("{base}/{new}")).await.map_err(say)?;
                    there.insert(low.clone(), new.clone());
                    new
                }
            };
        }
        let mut data = std::fs::read(&item.from).map_err(|e| format!("Can't read {}: {e}", item.from.display()))?;
        if item.text {
            data = games::without_returns(data);
        }
        // Under another name until it is whole, so that a pulled cable leaves no half file.
        put(&mut afc, &half, &data, |_| {}).await.map_err(say)?;
        let target = if real.is_empty() { format!("{base}/{name}") } else { format!("{base}/{real}/{name}") };
        // A stand-in goes first, whatever its spelling.
        if let Some(old) = there.get(&item.to.to_lowercase()) {
            afc.remove(format!("{base}/{old}")).await.map_err(say)?;
        }
        afc.rename(half.as_str(), target.as_str()).await.map_err(say)?;
        tracing::info!("added {target}");
        done += item.bytes;
        added += 1;
    }
    Ok(added)
}
