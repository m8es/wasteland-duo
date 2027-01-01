//! Signing in with Apple and signing the app. The password goes to Apple only.

use futures::FutureExt;
use isideload::{
    anisette::{AnisetteClientInfo, remote_v3::{ANISETTE_STATE_KEY, RemoteV3AnisetteProvider}},
    auth::apple_account::{AppleAccount, TwoFactorCallbackParams, TwoFactorCallbackResponse},
    dev::{certificates::DevelopmentCertificate, developer_session::DeveloperSession, devices::DevicesApi},
    sideload::{
        SideloaderBuilder,
        builder::{ExtensionsBehavior, ExtensionsBehaviorSelection, MaxCertsBehavior},
        sideloader::Sideloader,
    },
    util::{
        callbacks::{ExtensionsBehaviorCallbackBox, MaxCertsCallbackBox},
        keyring_storage::KeyringStorage,
        storage::SideloadingStorage,
    },
};
use rootcause::prelude::*;
use std::{path::Path, sync::Arc};
use tokio::sync::oneshot;

pub type Signer = Sideloader<MaxCertsCallbackBox, ExtensionsBehaviorCallbackBox>;

/// Questions Apple's sign-in asks the person.
pub enum Question {
    Code { params: TwoFactorCallbackParams, answer: oneshot::Sender<TwoFactorCallbackResponse> },
    Certificates { list: Vec<DevelopmentCertificate>, answer: oneshot::Sender<Option<Vec<String>>> },
}

pub type Ask = Arc<dyn Fn(Question) + Send + Sync>;

const STORE: &str = "wasteland-duo";

fn storage() -> Box<KeyringStorage> {
    Box::new(KeyringStorage::new(STORE.into()))
}

async fn enter(email: &str, password: &str, ask: Ask) -> Result<AppleAccount, Report> {
    let code = move |params: TwoFactorCallbackParams| {
        let ask = ask.clone();
        async move {
            let (answer, wait) = oneshot::channel();
            ask(Question::Code { params, answer });
            Ok(wait.await.unwrap_or(TwoFactorCallbackResponse::Abort))
        }
        .boxed()
    };
    AppleAccount::builder(email)
        .anisette_provider(RemoteV3AnisetteProvider::default_provider()?.set_serial_number("0".into()).set_storage(storage()).set_client_info_override(Some(
            // The same Mac description iloader sends, until the servers report a new one themselves.
            AnisetteClientInfo {
                client_info: "<MacBookPro17,1> <Mac OS X;27.2.1;26B131> <com.apple.AuthKit/1 (com.apple.akd/1.0)>".into(),
                user_agent: "akd/1.0 CFNetwork/3896.200.61 Darwin/27.2.0".into(),
            },
        )))
        .login(password, Box::new(code))
        .await
}

pub async fn sign_in(email: &str, password: &str, ask: Ask) -> Result<Signer, Report> {
    let email = email.trim().to_lowercase();
    let mut tries = 0;
    let mut account = loop {
        match enter(&email, password, ask.clone()).await {
            Ok(account) => break account,
            Err(e) => {
                // Apple judges the machine identity apart from the password. A new one is made for the next try.
                // -29004 and -22410 come before the password is sent, so trying again can't lock the account.
                let words = format!("{e:?}");
                let machine = ["-29004", "-22410"].iter().any(|c| words.contains(c));
                if machine || words.contains("-22406") {
                    let _ = storage().delete(ANISETTE_STATE_KEY);
                }
                tries += 1;
                if !machine || tries >= 12 {
                    return Err(e);
                }
                tracing::info!("Apple refused the machine identity, trying a new one ({tries})");
                tokio::time::sleep(std::time::Duration::from_secs(2)).await;
            }
        }
    };
    let session = DeveloperSession::from_account(&mut account).await?;

    let certificates: MaxCertsCallbackBox = Box::new(move |list| {
        let ask = ask.clone();
        Box::pin(async move {
            let (answer, wait) = oneshot::channel();
            ask(Question::Certificates { list, answer });
            Ok(wait.await.unwrap_or(None))
        })
    });
    Ok(SideloaderBuilder::new(session, email)
        .machine_name("Wasteland Duo".into())
        .storage(storage())
        .extensions_behavior(ExtensionsBehaviorSelection::Fixed(ExtensionsBehavior::ReuseMain))
        .max_certs_behavior(MaxCertsBehavior::Prompt(certificates))
        .build())
}

/// Signs the app for this phone and installs it. Returns the day it runs out.
pub async fn install(
    signer: &mut Signer,
    provider: &impl idevice::provider::IdeviceProvider,
    name: &str,
    udid: &str,
    ipa: &Path,
    tell: impl Fn(f32) + Send + Sync,
) -> Result<Option<i64>, Report> {
    let team = signer.get_team().await?;
    signer.get_dev_session().ensure_device_registered(&team, name, udid, None).await?;
    tell(0.1);
    let (bundle, _) = signer.sign_app(ipa.to_path_buf(), Some(team), Some(async |p: f32| tell(0.1 + 0.5 * p)), None, Some(udid)).await?;
    let ends = std::fs::read(bundle.join("embedded.mobileprovision")).ok().and_then(|data| end_of(&data));
    isideload::sideload::install::install_app(provider, &bundle, |p| tell(0.6 + 0.004 * p as f32)).await?;
    let _ = std::fs::remove_dir_all(&bundle);
    Ok(ends)
}

/// The profile is a signed envelope around a readable list.
fn end_of(data: &[u8]) -> Option<i64> {
    let find = |what: &[u8]| data.windows(what.len()).position(|w| w == what);
    let (start, stop) = (find(b"<?xml")?, find(b"</plist>")? + 8);
    let list = plist::Value::from_reader_xml(data.get(start..stop)?).ok()?;
    let date: std::time::SystemTime = list.as_dictionary()?.get("ExpirationDate")?.as_date()?.into();
    Some(date.duration_since(std::time::UNIX_EPOCH).ok()?.as_secs() as i64)
}

pub fn remember(email: &str, password: &str) {
    if let Ok(entry) = keyring::Entry::new(STORE, &format!("password of {email}")) {
        let _ = entry.set_password(password);
    }
}

pub fn remembered(email: &str) -> Option<String> {
    keyring::Entry::new(STORE, &format!("password of {email}")).ok()?.get_password().ok()
}

pub fn forget(email: &str) {
    if let Ok(entry) = keyring::Entry::new(STORE, &format!("password of {email}")) {
        let _ = entry.delete_credential();
    }
}

/// Apple's errors in plain words.
pub fn plain(error: &str) -> String {
    let low = error.to_lowercase();
    let has = |words: &[&str]| words.iter().any(|w| low.contains(w));
    if has(&["-20970", "-29004", "-22410"]) {
        "Apple turned this installer away before it looked at the password, so your password is not the problem. Don't keep trying: this needs a newer installer.".into()
    } else if has(&["-20101", "-22406", "password is wrong"]) {
        "Apple refused the sign-in (it blames the email or password). If both work at account.apple.com, don't keep trying: Apple may be turning this installer away.".into()
    } else if has(&["-21669", "verification code"]) {
        "That code wasn't accepted. Press the button again to get a new one.".into()
    } else if has(&["-20209", "locked"]) && has(&["account"]) {
        "Apple has locked this account for now. Unlock it at iforgot.apple.com, then come back.".into()
    } else if has(&["dns", "connect error", "error sending request", "timed out"]) {
        "The internet connection didn't work. Check it and try again.".into()
    } else if has(&["maximum", "9401", "9412"]) && has(&["app id"]) {
        "A free Apple account can register ten apps a week, and this one has reached that. Try again in a few days.".into()
    } else if has(&["applicationverificationfailed", "maximum number of installed apps"]) {
        "A free Apple account can have three such apps on the phone at a time. Delete one of the others and try again.".into()
    } else if has(&["device locked", "passwordprotected"]) {
        "The phone is locked. Unlock it, keep it awake and try again.".into()
    } else {
        "That didn't work.".into()
    }
}

#[cfg(test)]
mod tests {
    use super::plain;

    #[test]
    fn apples_refusals_in_plain_words() {
        assert!(plain("Auth error -20970: Your account information was entered incorrectly.").contains("not the problem"));
        assert!(plain("Auth error -22406: Enter the correct password for this Apple Account.").contains("account.apple.com"));
    }
}
