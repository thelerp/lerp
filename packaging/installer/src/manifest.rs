use serde::Deserialize;
use std::sync::OnceLock;

pub const EMBEDDED_MANIFEST_TOML: &str = include_str!("../../manifest.toml");

#[derive(Debug, Deserialize)]
pub struct PackagingManifest {
    #[allow(dead_code)]
    pub schema_version: u32,
    pub qml_modules: Vec<String>,
    #[allow(dead_code)]
    pub shell_configs: Vec<String>,
    #[allow(dead_code)]
    pub repos: Vec<String>,
}

impl PackagingManifest {
    pub fn load_embedded() -> &'static PackagingManifest {
        static CACHE: OnceLock<PackagingManifest> = OnceLock::new();
        CACHE.get_or_init(|| {
            toml::from_str(EMBEDDED_MANIFEST_TOML)
                .expect("embedded packaging/manifest.toml must be valid TOML")
        })
    }
}

pub fn qml_modules() -> &'static [String] {
    &PackagingManifest::load_embedded().qml_modules
}

pub fn shell_configs() -> &'static [String] {
    &PackagingManifest::load_embedded().shell_configs
}

#[cfg(test)]
mod tests {
    use super::*;

    #[test]
    fn embedded_manifest_parses_and_contains_core_modules() {
        let m = PackagingManifest::load_embedded();
        assert_eq!(m.schema_version, 2);
        assert!(m.qml_modules.iter().any(|x| x == "Lerp/Settings"));
        assert!(m.qml_modules.iter().any(|x| x == "Lerp/System"));
        assert!(!m.qml_modules.iter().any(|x| x == "Lerp/SettingsBackend"));
        assert!(m.shell_configs.iter().any(|x| x == "Mac"));
        assert!(m.repos.iter().any(|x| x == "lerp"));
    }
}
