//! The HD textures of the Switch release of Super Mario Galaxy, read from a romfs folder the player extracted from their
//! own copy. Nothing here opens an NSP, XCI or NCA (that would mean decrypting them): a file of those kinds, or a folder
//! that holds only those, is refused with a message saying to choose the extracted romfs folder.
//!
//! The Switch release runs the Wii game's own data (its textures' bytes are the disc's) and draws a sharper picture in
//! place of a Wii texture when it has one. Those pictures are PNG files, named by a 64-bit key of the Wii texture they
//! replace (as read from a real copy of the 2025 release, 010099C022B96000):
//!
//!   <data>/texture_replace/<set>.hix + <set>.har   an index and an archive of PNGs; sets: MarioGalaxy, MarioGalaxy_Sub
//!                                                  and MarioGalaxy_<language> (en-US, es, es-419, ...)
//!   <data>/ondemand_texture_replace/MarioGalaxy/<key in decimal>.png   one level-0 picture each
//!
//! <data> is the romfs folder's `data` folder. The index: "HIDX", a little-endian u32 entry count, then 17-byte entries:
//! u64 key, u8 level (0 the full picture, 1 its half-size level, ...), u32 offset and u32 size in the archive's pictures,
//! all little-endian. The archive: "HARC", u32 entry count (the index's), u32 length of the pictures, then the pictures;
//! offsets count from byte 12. The 2025 release holds 1,974 textures' pictures (463 in its sets, 1,511 ondemand).
//!
//! How the key is made from a Wii texture is not known yet (it is no plain XXH64, XXH3, MD5 or SHA-1 of the texture's
//! bytes), so this module only reads what the folder holds; matching the pictures to the game's textures and writing
//! them as a texture pack (runtime/include/galaxy/render/texture_pack.h) is a step of its own.

use anyhow::{anyhow, bail, Context, Result};
use std::collections::BTreeSet;
use std::fs::{self, File};
use std::io::{Read, Seek, SeekFrom};
use std::path::{Path, PathBuf};

/// The PNG signature.
const PNG_SIGNATURE: [u8; 8] = [0x89, b'P', b'N', b'G', b'\r', b'\n', 0x1a, b'\n'];
/// The length of an index entry, in bytes.
const ENTRY_LEN: usize = 17;
/// Where an archive's pictures start, in bytes.
const HAR_DATA: u64 = 12;
/// An index with more entries than this is not one (the 2025 release's two large sets have 443 and 483).
const MAX_ENTRIES: u32 = 1 << 20;
/// A picture larger than this is not one (an 8192 x 8192 RGBA PNG stored with no compression is about 256 MiB).
const MAX_PICTURE: u32 = 256 << 20;
/// The sets' stem and the ondemand folder's own subfolder for Super Mario Galaxy.
const GAME: &str = "MarioGalaxy";

/// Packed or encrypted Switch files, which are never opened.
const PACKED_EXTENSIONS: [&str; 6] = ["nsp", "nsz", "xci", "xcz", "nca", "ncz"];
/// The message for packed Switch files.
const CHOOSE_ROMFS: &str = "NebulaCoop reads only a romfs folder you extracted from your own copy of the game, and never \
                            opens NSP, XCI or NCA files. Choose the extracted romfs folder instead";

/// Where a picture is.
#[derive(Clone, Debug, PartialEq, Eq)]
pub enum Place {
    /// In an archive of `SwitchTextures::sets` (its index there), `size` bytes at `offset` from the start of the file.
    Archive { set: usize, offset: u64, size: u32 },
    /// A file of its own.
    File(PathBuf),
}

/// One replacement picture: the key of the Wii texture it replaces, which level of it, and where it is.
#[derive(Clone, Debug, PartialEq, Eq)]
pub struct Picture {
    pub key: u64,
    pub level: u8,
    pub place: Place,
}

/// An index and its archive.
#[derive(Clone, Debug, PartialEq, Eq)]
pub struct Set {
    /// The files' stem ("MarioGalaxy", "MarioGalaxy_Sub", "MarioGalaxy_en-US").
    pub name: String,
    pub index: PathBuf,
    pub archive: PathBuf,
}

impl Set {
    /// The language the set's pictures are for ("en-US", the stem after "MarioGalaxy_", unless that is "Sub"); None
    /// for pictures of every language.
    pub fn language(&self) -> Option<&str> {
        let rest = self.name.strip_prefix(GAME)?.strip_prefix('_')?;
        (!rest.eq_ignore_ascii_case("sub") && !rest.is_empty()).then_some(rest)
    }
}

/// One index entry.
#[derive(Clone, Copy, Debug, PartialEq, Eq)]
pub struct Entry {
    pub key: u64,
    pub level: u8,
    /// From the start of the archive file.
    pub offset: u64,
    pub size: u32,
}

/// What a romfs folder holds of the Switch release's pictures.
#[derive(Debug, Default)]
pub struct SwitchTextures {
    /// The folder that holds texture_replace and ondemand_texture_replace.
    pub data: PathBuf,
    pub sets: Vec<Set>,
    pub pictures: Vec<Picture>,
    /// Files in the ondemand folder whose name is not a key in decimal with ".png" (their paths).
    pub skipped: Vec<PathBuf>,
}

/// Refuses a packed Switch file.
fn refuse_packed(path: &Path) -> Result<()> {
    let packed = path
        .extension()
        .and_then(|e| e.to_str())
        .is_some_and(|e| PACKED_EXTENSIONS.iter().any(|p| e.eq_ignore_ascii_case(p)));
    if packed {
        bail!("{}: {CHOOSE_ROMFS}", path.display());
    }
    Ok(())
}

/// A child folder by name in any letter case.
fn child_dir(folder: &Path, name: &str) -> Option<PathBuf> {
    let exact = folder.join(name);
    if exact.is_dir() {
        return Some(exact);
    }
    fs::read_dir(folder)
        .ok()?
        .flatten()
        .find(|e| e.file_name().to_str().is_some_and(|n| n.eq_ignore_ascii_case(name)) && e.path().is_dir())
        .map(|e| e.path())
}

/// Whether `folder` holds the release's pictures.
fn holds_pictures(folder: &Path) -> bool {
    child_dir(folder, "texture_replace").is_some() || child_dir(folder, "ondemand_texture_replace").is_some()
}

/// The folder holding the pictures, from the folder the player chose: that folder, its `data` folder, its `romfs`
/// folder's (or the romfs folder itself), or the same under one title folder (`<title id>/romfs`, as dumps and
/// emulators' mod folders lay them out).
pub fn find_data(chosen: &Path) -> Result<PathBuf> {
    refuse_packed(chosen)?;
    if !chosen.is_dir() {
        bail!("{} is not a folder: {CHOOSE_ROMFS}", chosen.display());
    }
    let mut candidates = vec![chosen.to_path_buf()];
    let expand = |folder: &Path, out: &mut Vec<PathBuf>| {
        if let Some(data) = child_dir(folder, "data") {
            out.push(data);
        }
        if let Some(romfs) = child_dir(folder, "romfs") {
            if let Some(data) = child_dir(&romfs, "data") {
                out.push(data);
            }
            out.push(romfs);
        }
    };
    expand(chosen, &mut candidates);
    if let Ok(entries) = fs::read_dir(chosen) {
        let mut titles: Vec<PathBuf> = entries.flatten().map(|e| e.path()).filter(|p| p.is_dir()).collect();
        titles.sort();
        for title in titles {
            expand(&title, &mut candidates);
        }
    }
    if let Some(found) = candidates.into_iter().find(|c| holds_pictures(c)) {
        return Ok(found);
    }
    // Only packed files: say what to do with them.
    let packed = fs::read_dir(chosen)
        .map(|entries| entries.flatten().any(|e| refuse_packed(&e.path()).is_err()))
        .unwrap_or(false);
    if packed {
        bail!("{} holds packed Switch files: {CHOOSE_ROMFS}", chosen.display());
    }
    bail!(
        "{} holds no texture_replace or ondemand_texture_replace folder: choose the romfs folder you extracted from the \
         Switch release of Super Mario Galaxy",
        chosen.display()
    )
}

fn read_u32(bytes: &[u8], at: usize) -> u32 {
    u32::from_le_bytes(bytes[at..at + 4].try_into().expect("four bytes"))
}

/// An index's entries, checked against its archive's first 12 bytes and length: the entry counts agree, the pictures'
/// length is the rest of the archive, and every picture is inside it.
pub fn parse_index(index: &[u8], archive_head: &[u8], archive_len: u64) -> Result<Vec<Entry>> {
    if index.len() < 8 || &index[..4] != b"HIDX" {
        bail!("not an index (no HIDX)");
    }
    if archive_head.len() < HAR_DATA as usize || &archive_head[..4] != b"HARC" || archive_len < HAR_DATA {
        bail!("not an archive (no HARC)");
    }
    let count = read_u32(index, 4);
    if count > MAX_ENTRIES {
        bail!("{count} entries is more than an index holds");
    }
    if index.len() - 8 != count as usize * ENTRY_LEN {
        bail!("{} bytes are not {count} entries of {ENTRY_LEN} bytes", index.len() - 8);
    }
    if read_u32(archive_head, 4) != count {
        bail!("the archive has {} pictures and its index {count}", read_u32(archive_head, 4));
    }
    let pictures_len = u64::from(read_u32(archive_head, 8));
    if pictures_len != archive_len - HAR_DATA {
        bail!("the archive says {pictures_len} bytes of pictures and has {}", archive_len - HAR_DATA);
    }
    let mut entries = Vec::with_capacity(count as usize);
    for n in 0..count as usize {
        let at = 8 + n * ENTRY_LEN;
        let key = u64::from_le_bytes(index[at..at + 8].try_into().expect("eight bytes"));
        let level = index[at + 8];
        let offset = HAR_DATA + u64::from(read_u32(index, at + 9));
        let size = read_u32(index, at + 13);
        if size > MAX_PICTURE || offset + u64::from(size) > archive_len {
            bail!("entry {n}: {size} bytes at {offset} pass the archive's end ({archive_len} bytes)");
        }
        entries.push(Entry { key, level, offset, size });
    }
    Ok(entries)
}

/// A key from an ondemand picture's file stem: the key in decimal.
fn key_from_stem(stem: &str) -> Option<u64> {
    if stem.is_empty() || !stem.bytes().all(|b| b.is_ascii_digit()) {
        return None;
    }
    stem.parse().ok()
}

/// Every file under `folder` (links not followed), sorted.
fn files_under(folder: &Path, out: &mut Vec<PathBuf>) -> Result<()> {
    let mut entries: Vec<_> = fs::read_dir(folder).with_context(|| folder.display().to_string())?.flatten().collect();
    entries.sort_by_key(|e| e.file_name());
    for entry in entries {
        let kind = entry.file_type()?;
        if kind.is_dir() {
            files_under(&entry.path(), out)?;
        } else if kind.is_file() {
            out.push(entry.path());
        }
    }
    Ok(())
}

impl SwitchTextures {
    /// Reads the indexes and lists the loose pictures under the folder the player chose (find_data). Opens no archive's
    /// pictures: picture() reads one.
    pub fn open(chosen: &Path) -> Result<Self> {
        let data = find_data(chosen)?;
        let mut found = SwitchTextures { data: data.clone(), ..Default::default() };
        if let Some(folder) = child_dir(&data, "texture_replace") {
            let mut indexes: Vec<PathBuf> = fs::read_dir(&folder)
                .with_context(|| folder.display().to_string())?
                .flatten()
                .map(|e| e.path())
                .filter(|p| p.extension().and_then(|e| e.to_str()).is_some_and(|e| e.eq_ignore_ascii_case("hix")))
                .collect();
            indexes.sort();
            for index in indexes {
                let name = index.file_stem().and_then(|s| s.to_str()).unwrap_or_default().to_string();
                let archive = ["har", "HAR"].iter().map(|e| index.with_extension(e)).find(|p| p.is_file()).ok_or_else(|| {
                    anyhow!("{}: no {name}.har beside it", index.display())
                })?;
                let archive_len = fs::metadata(&archive)?.len();
                let mut head = [0u8; HAR_DATA as usize];
                let read = File::open(&archive)?.read(&mut head).with_context(|| archive.display().to_string())?;
                let bytes = fs::read(&index).with_context(|| index.display().to_string())?;
                let entries =
                    parse_index(&bytes, &head[..read], archive_len).with_context(|| format!("{}", index.display()))?;
                let set = found.sets.len();
                found.pictures.extend(entries.into_iter().map(|e| Picture {
                    key: e.key,
                    level: e.level,
                    place: Place::Archive { set, offset: e.offset, size: e.size },
                }));
                found.sets.push(Set { name, index, archive });
            }
        }
        if let Some(ondemand) = child_dir(&data, "ondemand_texture_replace") {
            let game = child_dir(&ondemand, GAME).unwrap_or(ondemand);
            let mut files = Vec::new();
            files_under(&game, &mut files)?;
            for file in files {
                let png = file.extension().and_then(|e| e.to_str()).is_some_and(|e| e.eq_ignore_ascii_case("png"));
                match file.file_stem().and_then(|s| s.to_str()).and_then(key_from_stem) {
                    Some(key) if png => found.pictures.push(Picture { key, level: 0, place: Place::File(file) }),
                    _ => found.skipped.push(file),
                }
            }
        }
        Ok(found)
    }

    /// A picture's bytes, checked to be a PNG.
    pub fn picture(&self, picture: &Picture) -> Result<Vec<u8>> {
        let (bytes, from) = match &picture.place {
            Place::Archive { set, offset, size } => {
                let set = self.sets.get(*set).ok_or_else(|| anyhow!("no set {set}"))?;
                let mut file = File::open(&set.archive).with_context(|| set.archive.display().to_string())?;
                file.seek(SeekFrom::Start(*offset))?;
                let mut bytes = vec![0u8; *size as usize];
                file.read_exact(&mut bytes).with_context(|| format!("{} at {offset}", set.archive.display()))?;
                (bytes, format!("{} at {offset}", set.archive.display()))
            }
            Place::File(path) => {
                let len = fs::metadata(path).with_context(|| path.display().to_string())?.len();
                if len > u64::from(MAX_PICTURE) {
                    bail!("{}: {len} bytes is more than a picture", path.display());
                }
                (fs::read(path).with_context(|| path.display().to_string())?, path.display().to_string())
            }
        };
        if !bytes.starts_with(&PNG_SIGNATURE) {
            bail!("{from}: not a PNG");
        }
        Ok(bytes)
    }

    /// What the folder holds, as one JSON line: the data folder; each set's name, language, entries, textures (keys)
    /// and highest level; the loose pictures; the files skipped; and the textures (keys) of all of them together.
    pub fn to_json(&self) -> String {
        let sets: Vec<serde_json::Value> = self
            .sets
            .iter()
            .enumerate()
            .map(|(n, set)| {
                let of_set = || self.pictures.iter().filter(move |p| matches!(p.place, Place::Archive { set, .. } if set == n));
                let keys: BTreeSet<u64> = of_set().map(|p| p.key).collect();
                serde_json::json!({
                    "name": set.name,
                    "language": set.language(),
                    "entries": of_set().count(),
                    "textures": keys.len(),
                    "top_level": of_set().map(|p| p.level).max(),
                })
            })
            .collect();
        let loose = self.pictures.iter().filter(|p| matches!(p.place, Place::File(_))).count();
        let textures: BTreeSet<u64> = self.pictures.iter().map(|p| p.key).collect();
        serde_json::json!({
            "data": self.data.display().to_string(),
            "sets": sets,
            "loose": loose,
            "skipped": self.skipped.len(),
            "textures": textures.len(),
        })
        .to_string()
    }
}

/// The size of a PNG's picture, from its header.
pub fn png_size(bytes: &[u8]) -> Option<(u32, u32)> {
    if bytes.len() < 24 || !bytes.starts_with(&PNG_SIGNATURE) || &bytes[12..16] != b"IHDR" {
        return None;
    }
    let be = |at: usize| u32::from_be_bytes(bytes[at..at + 4].try_into().expect("four bytes"));
    Some((be(16), be(20)))
}

#[cfg(test)]
mod tests {
    use super::*;

    /// A PNG of `w` x `h` grey pixels.
    fn png(w: u32, h: u32) -> Vec<u8> {
        let mut out = Vec::new();
        {
            let mut encoder = png::Encoder::new(&mut out, w, h);
            encoder.set_color(png::ColorType::Grayscale);
            let mut writer = encoder.write_header().unwrap();
            writer.write_image_data(&vec![128u8; (w * h) as usize]).unwrap();
        }
        out
    }

    /// A made-up index and archive of `pictures` (key, level, PNG), laid out as the release's.
    fn set(pictures: &[(u64, u8, Vec<u8>)]) -> (Vec<u8>, Vec<u8>) {
        let mut index = b"HIDX".to_vec();
        index.extend((pictures.len() as u32).to_le_bytes());
        let mut body: Vec<u8> = Vec::new();
        for (key, level, bytes) in pictures {
            index.extend(key.to_le_bytes());
            index.push(*level);
            index.extend((body.len() as u32).to_le_bytes());
            index.extend((bytes.len() as u32).to_le_bytes());
            body.extend(bytes);
        }
        let mut archive = b"HARC".to_vec();
        archive.extend((pictures.len() as u32).to_le_bytes());
        archive.extend((body.len() as u32).to_le_bytes());
        archive.extend(body);
        (index, archive)
    }

    fn write_set(folder: &Path, name: &str, pictures: &[(u64, u8, Vec<u8>)]) {
        let (index, archive) = set(pictures);
        fs::create_dir_all(folder).unwrap();
        fs::write(folder.join(format!("{name}.hix")), index).unwrap();
        fs::write(folder.join(format!("{name}.har")), archive).unwrap();
    }

    #[test]
    fn reads_sets_and_loose_pictures() {
        let dir = tempfile::tempdir().unwrap();
        let data = dir.path().join("010099C022B96000").join("romfs").join("data");
        let small = png(4, 2);
        let large = png(16, 8);
        let replace = data.join("texture_replace");
        write_set(&replace, "MarioGalaxy", &[(0x8ade_afd1_bfbb_57d9, 0, large.clone()), (0x8ade_afd1_bfbb_57d9, 1, small.clone())]);
        write_set(&replace, "MarioGalaxy_Sub", &[(7, 0, small.clone())]);
        write_set(&replace, "MarioGalaxy_en-US", &[(9, 0, small.clone())]);
        let ondemand = data.join("ondemand_texture_replace").join("MarioGalaxy");
        fs::create_dir_all(&ondemand).unwrap();
        fs::write(ondemand.join("10012862731307295581.png"), &large).unwrap();
        fs::write(ondemand.join("notes.txt"), b"x").unwrap();
        fs::write(ondemand.join("abc.png"), &small).unwrap();
        fs::write(ondemand.join("99999999999999999999.png"), &small).unwrap();

        let found = SwitchTextures::open(dir.path()).unwrap();
        assert_eq!(found.data, data);
        let names: Vec<&str> = found.sets.iter().map(|s| s.name.as_str()).collect();
        assert_eq!(names, ["MarioGalaxy", "MarioGalaxy_Sub", "MarioGalaxy_en-US"]);
        let languages: Vec<Option<&str>> = found.sets.iter().map(Set::language).collect();
        assert_eq!(languages, [None, None, Some("en-US")]);
        assert_eq!(found.pictures.len(), 5);
        // abc.png, notes.txt and a number past u64.
        assert_eq!(found.skipped.len(), 3);
        assert_eq!(found.pictures[1].level, 1);
        assert_eq!(png_size(&found.picture(&found.pictures[0]).unwrap()), Some((16, 8)));
        assert_eq!(found.picture(&found.pictures[1]).unwrap(), small);
        assert_eq!(found.picture(&found.pictures[3]).unwrap(), small);
        let loose = &found.pictures[4];
        assert_eq!(loose.key, 10012862731307295581);
        assert_eq!(png_size(&found.picture(loose).unwrap()), Some((16, 8)));

        let json: serde_json::Value = serde_json::from_str(&found.to_json()).unwrap();
        assert_eq!(json["sets"][0]["entries"], 2);
        assert_eq!(json["sets"][0]["textures"], 1);
        assert_eq!(json["sets"][0]["top_level"], 1);
        assert_eq!(json["sets"][2]["language"], "en-US");
        assert_eq!(json["loose"], 1);
        assert_eq!(json["skipped"], 3);
        assert_eq!(json["textures"], 4);
    }

    #[test]
    fn finds_the_data_folder_in_each_layout() {
        for layout in ["", "data", "romfs", "romfs/data", "010099C022B96000/romfs", "010099C022B96000/romfs/data"] {
            let dir = tempfile::tempdir().unwrap();
            let data = if layout.is_empty() { dir.path().to_path_buf() } else { dir.path().join(layout) };
            fs::create_dir_all(data.join("ondemand_texture_replace")).unwrap();
            assert_eq!(find_data(dir.path()).unwrap(), data, "{layout}");
        }
    }

    #[test]
    fn refuses_packed_files() {
        let dir = tempfile::tempdir().unwrap();
        let nsp = dir.path().join("Super Mario Galaxy [010099C022B96000][v0].nsp");
        fs::write(&nsp, b"PFS0").unwrap();
        let error = find_data(&nsp).unwrap_err().to_string();
        assert!(error.contains("never opens NSP"), "{error}");
        let error = find_data(dir.path()).unwrap_err().to_string();
        assert!(error.contains("packed Switch files"), "{error}");
        let empty = tempfile::tempdir().unwrap();
        let error = find_data(empty.path()).unwrap_err().to_string();
        assert!(error.contains("no texture_replace"), "{error}");
    }

    #[test]
    fn refuses_broken_indexes() {
        let (index, archive) = set(&[(7, 0, png(2, 2))]);
        let (head, len) = (&archive[..12], archive.len() as u64);
        assert_eq!(parse_index(&index, head, len).unwrap(), [Entry { key: 7, level: 0, offset: 12, size: (len - 12) as u32 }]);
        // The archive shorter than it says, an entry passing its end.
        assert!(parse_index(&index, head, len - 1).is_err());
        let mut short = head.to_vec();
        short[8..12].copy_from_slice(&((len - 13) as u32).to_le_bytes());
        assert!(parse_index(&index, &short, len).unwrap_err().to_string().contains("bytes of pictures"));
        // Bytes that make no whole entries; counts that differ.
        assert!(parse_index(&index[..index.len() - 1], head, len).is_err());
        let mut two = head.to_vec();
        two[4] = 2;
        assert!(parse_index(&index, &two, len).unwrap_err().to_string().contains("its index 1"));
        // No magic in either; too many entries.
        assert!(parse_index(b"XXXX\0\0\0\0", head, len).is_err());
        assert!(parse_index(&index, b"XXXX\0\0\0\0\0\0\0\0", len).is_err());
        assert!(parse_index(&[b"HIDX".as_slice(), &u32::MAX.to_le_bytes()].concat(), head, len).is_err());
    }

    #[test]
    fn refuses_a_picture_that_is_not_a_png() {
        let dir = tempfile::tempdir().unwrap();
        write_set(&dir.path().join("texture_replace"), "MarioGalaxy", &[(1, 0, b"DDS not a png".to_vec())]);
        let found = SwitchTextures::open(dir.path()).unwrap();
        assert!(found.picture(&found.pictures[0]).unwrap_err().to_string().contains("not a PNG"));
    }
}
