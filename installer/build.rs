use std::{env, fs, path::Path};

fn main() {
    println!("cargo:rerun-if-env-changed=DUO_IPA");
    let out = Path::new(&env::var("OUT_DIR").unwrap()).join("app.ipa");
    match env::var("DUO_IPA") {
        Ok(ipa) => {
            println!("cargo:rerun-if-changed={ipa}");
            fs::copy(ipa, out).expect("DUO_IPA can't be read");
        }
        Err(_) => fs::write(out, b"").unwrap(),
    }
    if env::var("CARGO_CFG_TARGET_OS").as_deref() == Ok("windows") {
        let mut res = winresource::WindowsResource::new();
        res.set_icon("icon.ico");
        res.set("ProductName", "Wasteland Duo");
        res.set("FileDescription", "Wasteland Duo installer");
        if let Err(e) = res.compile() {
            println!("cargo:warning=no icon: {e}");
        }
    }
}
