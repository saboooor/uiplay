use directories::ProjectDirs;
use serde::{Deserialize, Serialize};
use std::{
    fs, io,
    path::{Path, PathBuf},
};

#[derive(Clone, Debug, PartialEq, Serialize, Deserialize)]
#[serde(default)]
pub struct Settings {
    pub name: String,
    pub device_id: String,
    pub artwork: bool,
    pub volume: u8,
    pub tint: Tint,
}

#[derive(Clone, Copy, Debug, Default, PartialEq, Eq, Serialize, Deserialize)]
#[serde(rename_all = "snake_case")]
pub enum Background {
    Custom,
    Off,
    #[default]
    #[serde(other)]
    Artwork,
}

#[derive(Clone, Copy, Debug, PartialEq, Eq, Serialize, Deserialize)]
#[serde(default)]
pub struct Tint {
    pub background: Background,
    pub color: u32,
    pub strength: u8,
}

impl Default for Tint {
    fn default() -> Self {
        Self {
            background: Background::Artwork,
            color: 0x45285e,
            strength: 70,
        }
    }
}

impl Default for Settings {
    fn default() -> Self {
        Self {
            name: "UiPlay".into(),
            device_id: String::new(),
            artwork: true,
            volume: 100,
            tint: Tint::default(),
        }
    }
}

pub fn settings_path() -> Option<PathBuf> {
    ProjectDirs::from("ca", "saboor", "UiPlay GPUI")
        .map(|dirs| dirs.config_dir().join("receiver.json"))
}

impl Settings {
    pub fn load(path: &Path) -> io::Result<Self> {
        let data = match fs::read(path) {
            Err(error) if error.kind() == io::ErrorKind::NotFound => return Ok(Self::default()),
            result => result?,
        };
        let mut settings: Self = serde_json::from_slice(&data)?;
        settings.volume = settings.volume.min(100);
        settings.tint.strength = settings.tint.strength.min(100);
        if settings.tint.color > 0xffffff {
            settings.tint.color = Tint::default().color;
        }
        if !valid_name(&settings.name) {
            settings.name = Self::default().name;
        }
        Ok(settings)
    }

    pub fn save(&self, path: &Path) -> io::Result<()> {
        let dir = path.parent().ok_or(io::ErrorKind::InvalidInput)?;
        fs::create_dir_all(dir)?;
        let temp = tempfile::NamedTempFile::new_in(dir)?;
        serde_json::to_writer_pretty(temp.as_file(), self)?;
        temp.persist(path)?;
        Ok(())
    }
}

pub fn valid_name(name: &str) -> bool {
    let name = name.trim();
    !name.is_empty() && name.len() <= 50 && !name.chars().any(char::is_control)
}

#[cfg(test)]
mod tests {
    use super::*;

    #[test]
    fn settings_survive_replacement_and_old_or_malformed_files() {
        let dir = tempfile::tempdir().unwrap();
        let path = dir.path().join("private/receiver.json");
        let mut settings = Settings::load(&path).unwrap();
        settings.save(&path).unwrap();
        settings.name = "Atelier 🎧".into();
        settings.volume = 46;
        settings.tint = Tint {
            background: Background::Custom,
            color: 0x0088ff,
            strength: 58,
        };
        settings.save(&path).unwrap();
        assert_eq!(Settings::load(&path).unwrap(), settings);
        fs::write(&path, r#"{"name":" ", "volume":200}"#).unwrap();
        assert_eq!(Settings::load(&path).unwrap(), Settings::default());
        fs::write(
            &path,
            r#"{"name":"Studio","tint":{"background":"unknown","color":16777216,"strength":240}}"#,
        )
        .unwrap();
        let loaded = Settings::load(&path).unwrap();
        assert_eq!(loaded.name, "Studio");
        assert_eq!(
            loaded.tint,
            Tint {
                strength: 100,
                ..Tint::default()
            }
        );
        fs::write(&path, "{").unwrap();
        assert!(Settings::load(&path).is_err());
        assert!(!valid_name(&"🎧".repeat(13)));
    }
}
