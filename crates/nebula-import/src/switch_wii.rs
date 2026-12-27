//! The Wii textures inside the Switch release's own game files (the romfs folder the player extracted), read so that the
//! release's HD pictures (switch_textures.rs) can be told apart by which Wii texture each replaces.
//!
//! The release keeps the Wii game's files with their headers and tables byte-swapped to little-endian, each field by
//! its own size (an archive's "RARC" reads "CRAR", a model's "J3D2bdl4" reads "2D3J4ldb"), but every texture's texels and
//! palette as the Wii has them. So a texture read here hashes as a Dolphin pack names it (cook/texture.rs xxh64 of its
//! first level, source_palette_hash of its palette), and a pack named that way finds the game's own texture whichever
//! disc the player imported (runtime/include/galaxy/dolphin_pack.h).
//!
//! Read: Yaz0 archives (any folder of the romfs but data/, AudioRes/ and MovieData/), their models' TEX1 sections (bdl,
//! bmd), BTI files and TPL files. Anything else, or anything that does not read as one, is passed over.

use crate::cook::archive;
use crate::cook::budget;
use crate::cook::texture::{self, Format, Image, PaletteFormat};
use anyhow::{bail, Context, Result};
use std::collections::HashSet;
use std::fs;
use std::path::{Path, PathBuf};

/// A Wii texture as the Switch release holds it.
#[derive(Clone, Debug)]
pub struct WiiTexture {
    /// Where it was first found: "<file under the romfs>:<member>[#<index>]".
    pub origin: String,
    pub format: Format,
    pub width: u32,
    pub height: u32,
    /// The first level's bytes, as the Wii has them.
    pub level0: Vec<u8>,
    /// The palette's bytes and format, for a colour-indexed texture.
    pub palette: Option<(Vec<u8>, PaletteFormat)>,
}

impl WiiTexture {
    fn image(&self) -> Image<'_> {
        Image {
            format: self.format,
            width: self.width,
            height: self.height,
            levels: 1,
            data: &self.level0,
            palette: self.palette.as_ref().map(|(bytes, format)| (bytes.as_slice(), *format)),
        }
    }

    /// The hash a Dolphin pack names it by: xxh64 of its first level.
    pub fn image_hash(&self) -> u64 {
        texture::xxh64(&self.level0)
    }

    /// The hash of the palette entries it uses, as a Dolphin pack names it; 0 for a texture without a palette.
    pub fn palette_hash(&self) -> u64 {
        texture::source_palette_hash(&self.image())
    }

    /// The Dolphin pack file name it goes by, without the extension: tex1_<w>x<h>_<hash>[_<palette hash>]_<format>.
    pub fn dolphin_stem(&self) -> String {
        let mut out = format!("tex1_{}x{}_{:016x}", self.width, self.height, self.image_hash());
        if self.format.indexed() {
            out += &format!("_{:016x}", self.palette_hash());
        }
        out + &format!("_{}", self.format as u8)
    }

    /// Its first level as RGBA texels, as the console draws it.
    pub fn rgba(&self) -> Result<Vec<[u8; 4]>> {
        texture::first_level_rgba(&self.image())
    }
}

fn le16(bytes: &[u8], at: usize) -> Result<u16> {
    Ok(u16::from_le_bytes(bytes.get(at..at + 2).context("a field past the data's end")?.try_into().unwrap()))
}

fn le32(bytes: &[u8], at: usize) -> Result<u32> {
    Ok(u32::from_le_bytes(bytes.get(at..at + 4).context("a field past the data's end")?.try_into().unwrap()))
}

/// "RARC" as the release's archives begin.
const SWAPPED_RARC: &[u8; 4] = b"CRAR";
/// "TEX1" as the release's models name the section.
const SWAPPED_TEX1: &[u8; 4] = b"1XET";
/// A TPL file's first word.
const TPL_MAGIC: u32 = 0x0020_AF30;
/// An archive entry's folder flag (the top byte of its second word).
const FLAG_FOLDER: u32 = 0x02;
/// Past this a texture is not one the Wii could draw.
const MAX_SIDE: u32 = 1024;

/// A little-endian archive's files: (name, bytes, expanded when compressed). Folders' structure is not needed, so the
/// entries are read in table order.
pub fn swapped_members(arc: &[u8]) -> Result<Vec<(String, Vec<u8>)>> {
    if arc.len() < 0x40 || &arc[..4] != SWAPPED_RARC {
        bail!("not a little-endian archive");
    }
    let data_start = le32(arc, 0x0C)? as usize + 0x20;
    let entry_count = le32(arc, 0x28)? as usize;
    let entry_at = le32(arc, 0x2C)? as usize + 0x20;
    let strings_at = le32(arc, 0x34)? as usize + 0x20;
    if data_start > arc.len() || entry_at.checked_add(entry_count * 0x14).is_none_or(|end| end > arc.len()) {
        bail!("an archive whose tables pass its end");
    }
    let mut out = Vec::new();
    for e in 0..entry_count {
        let at = entry_at + e * 0x14;
        let word = le32(arc, at + 4)?;
        if (word >> 24) & FLAG_FOLDER != 0 {
            continue;
        }
        let name_at = strings_at + (word & 0xFFFF) as usize;
        let Some(end) = arc.get(name_at..).and_then(|s| s.iter().position(|b| *b == 0)) else { continue };
        let name = String::from_utf8_lossy(&arc[name_at..name_at + end]).into_owned();
        if name == "." || name == ".." {
            continue;
        }
        let (offset, size) = (le32(arc, at + 8)? as usize, le32(arc, at + 12)? as usize);
        let Some(bytes) = arc.get(data_start + offset..data_start + offset + size) else { continue };
        let bytes = if archive::is_compressed(bytes) { archive::expand(bytes)? } else { bytes.to_vec() };
        out.push((name, bytes));
    }
    Ok(out)
}

/// A little-endian BTI header at `at` (its offsets from `at`) as a texture.
fn bti(file: &[u8], at: usize, origin: String) -> Option<WiiTexture> {
    let format = Format::from_code(u32::from(*file.get(at)?))?;
    let (width, height) = (u32::from(le16(file, at + 2).ok()?), u32::from(le16(file, at + 4).ok()?));
    if width == 0 || height == 0 || width > MAX_SIDE || height > MAX_SIDE {
        return None;
    }
    let data_at = at + le32(file, at + 0x1C).ok()? as usize;
    let level0 = file.get(data_at..data_at + format.level_bytes(width, height))?.to_vec();
    let palette = if format.indexed() {
        let entries = usize::from(le16(file, at + 0x0A).ok()?);
        let palette_at = at + le32(file, at + 0x0C).ok()? as usize;
        let palette_format = PaletteFormat::from_code(u32::from(*file.get(at + 9)?))?;
        Some((file.get(palette_at..palette_at + entries * 2)?.to_vec(), palette_format))
    } else {
        None
    };
    Some(WiiTexture { origin, format, width, height, level0, palette })
}

/// A little-endian model's textures (its TEX1 section's headers).
fn model_textures(file: &[u8], origin: &str, out: &mut Vec<WiiTexture>) {
    let mut at = 0x20usize;
    while let (Some(tag), Ok(size)) = (file.get(at..at + 4), le32(file, at + 4)) {
        if size < 8 {
            return;
        }
        if tag == SWAPPED_TEX1 {
            let (Ok(count), Ok(headers)) = (le16(file, at + 8), le32(file, at + 0x0C)) else { return };
            for n in 0..usize::from(count) {
                out.extend(bti(file, at + headers as usize + n * 0x20, format!("{origin}#{n}")));
            }
            return;
        }
        at += size as usize;
    }
}

/// A little-endian TPL file's textures.
fn tpl_textures(file: &[u8], origin: &str, out: &mut Vec<WiiTexture>) {
    let (Ok(TPL_MAGIC), Ok(count), Ok(table)) = (le32(file, 0), le32(file, 4), le32(file, 8)) else { return };
    for n in 0..count.min(1024) as usize {
        let (Ok(image_at), Ok(palette_at)) = (le32(file, table as usize + n * 8), le32(file, table as usize + n * 8 + 4)) else { return };
        let image_at = image_at as usize;
        let read = || -> Option<WiiTexture> {
            let height = u32::from(le16(file, image_at).ok()?);
            let width = u32::from(le16(file, image_at + 2).ok()?);
            let format = Format::from_code(le32(file, image_at + 4).ok()?)?;
            if width == 0 || height == 0 || width > MAX_SIDE || height > MAX_SIDE {
                return None;
            }
            let data_at = le32(file, image_at + 8).ok()? as usize;
            let level0 = file.get(data_at..data_at + format.level_bytes(width, height))?.to_vec();
            let palette = if format.indexed() {
                let at = palette_at as usize;
                let entries = usize::from(le16(file, at).ok()?);
                let palette_format = PaletteFormat::from_code(le32(file, at + 4).ok()?)?;
                let bytes_at = le32(file, at + 8).ok()? as usize;
                Some((file.get(bytes_at..bytes_at + entries * 2)?.to_vec(), palette_format))
            } else {
                None
            };
            Some(WiiTexture { origin: format!("{origin}#{n}"), format, width, height, level0, palette })
        };
        out.extend(read());
    }
}

/// The textures of one member of an archive.
fn member_textures(name: &str, bytes: &[u8], origin: &str, out: &mut Vec<WiiTexture>) {
    let lower = name.to_ascii_lowercase();
    if lower.ends_with(".bti") {
        out.extend(bti(bytes, 0, origin.to_string()));
    } else if lower.ends_with(".tpl") {
        tpl_textures(bytes, origin, out);
    } else if bytes.get(..4) == Some(b"2D3J") {
        model_textures(bytes, origin, out);
    }
}

/// The archives of a romfs folder that can hold textures, sorted.
fn archives(romfs: &Path) -> Result<Vec<PathBuf>> {
    let mut out = Vec::new();
    let mut folders = vec![romfs.to_path_buf()];
    while let Some(folder) = folders.pop() {
        for entry in fs::read_dir(&folder).with_context(|| folder.display().to_string())?.flatten() {
            let path = entry.path();
            let kind = entry.file_type()?;
            let name = entry.file_name().to_string_lossy().to_ascii_lowercase();
            if kind.is_dir() {
                if folder != romfs || !matches!(name.as_str(), "data" | "audiores" | "moviedata") {
                    folders.push(path);
                }
            } else if kind.is_file() && (name.ends_with(".arc") || name.ends_with(".szs")) {
                out.push(path);
            }
        }
    }
    out.sort();
    Ok(out)
}

/// Every Wii texture of the romfs folder (the one holding ObjectData), each once: the same texels, size, format and
/// palette found again are left out. `progress(done, total)` is called after each archive.
pub fn wii_textures(romfs: &Path, progress: &mut dyn FnMut(usize, usize)) -> Result<Vec<WiiTexture>> {
    let files = archives(romfs)?;
    let mut seen = HashSet::new();
    let mut out = Vec::new();
    for (done, path) in files.iter().enumerate() {
        // Each archive is one file's budget, as the cook gives each.
        let _budget = budget::scope(budget::MOD_FILE);
        let read = || -> Result<Vec<WiiTexture>> {
            let raw = fs::read(path)?;
            let arc = if archive::is_compressed(&raw) { archive::expand(&raw)? } else { raw };
            let mut found = Vec::new();
            let at = path.strip_prefix(romfs).unwrap_or(path).to_string_lossy().replace('\\', "/");
            for (name, bytes) in swapped_members(&arc)? {
                member_textures(&name, &bytes, &format!("{at}:{name}"), &mut found);
            }
            Ok(found)
        };
        // A file that does not read is passed over: the release has a few of other kinds under the same names.
        for found in read().unwrap_or_default() {
            if seen.insert((found.image_hash(), found.palette_hash(), found.width, found.height, found.format as u8)) {
                out.push(found);
            }
        }
        progress(done + 1, files.len());
    }
    Ok(out)
}

/// The romfs folder (the one holding ObjectData) of the folder holding the pictures (switch_textures::find_data): its
/// parent when it is the romfs folder's `data`.
pub fn romfs_of(data: &Path) -> PathBuf {
    match data.parent() {
        Some(parent) if data.file_name().is_some_and(|n| n.eq_ignore_ascii_case("data")) => parent.to_path_buf(),
        _ => data.to_path_buf(),
    }
}

#[cfg(test)]
pub(crate) mod tests {
    use super::*;

    /// A made-up little-endian archive of `files`, laid out as the release's.
    pub(crate) fn swapped_archive(files: &[(&str, &[u8])]) -> Vec<u8> {
        let mut strings = b".\0..\0".to_vec();
        let mut entries = Vec::new();
        let mut data = Vec::new();
        for (n, (name, bytes)) in files.iter().enumerate() {
            let name_at = strings.len() as u32;
            strings.extend(name.as_bytes());
            strings.push(0);
            entries.extend((n as u16).to_le_bytes());
            entries.extend(0u16.to_le_bytes());
            entries.extend((0x01u32 << 24 | name_at).to_le_bytes());
            entries.extend((data.len() as u32).to_le_bytes());
            entries.extend((bytes.len() as u32).to_le_bytes());
            entries.extend(0u32.to_le_bytes());
            data.extend(*bytes);
            while data.len() % 32 != 0 {
                data.push(0);
            }
        }
        // A folder entry, which is passed over.
        entries.extend(0xFFFFu16.to_le_bytes());
        entries.extend(0u16.to_le_bytes());
        entries.extend((0x02u32 << 24).to_le_bytes());
        entries.extend([0u8; 12]);
        let entry_at = 0x40u32;
        let strings_at = entry_at + entries.len() as u32;
        let data_at = strings_at + strings.len() as u32;
        let mut out = vec![0u8; 0x40];
        out[..4].copy_from_slice(SWAPPED_RARC);
        out[0x0C..0x10].copy_from_slice(&(data_at - 0x20).to_le_bytes());
        out[0x28..0x2C].copy_from_slice(&((files.len() + 1) as u32).to_le_bytes());
        out[0x2C..0x30].copy_from_slice(&(entry_at - 0x20).to_le_bytes());
        out[0x34..0x38].copy_from_slice(&(strings_at - 0x20).to_le_bytes());
        out.extend(entries);
        out.extend(strings);
        out.extend(data);
        out
    }

    /// A made-up little-endian BTI file of an 8x8 I8 texture whose texels are `texel`.
    pub(crate) fn swapped_bti(texel: u8) -> Vec<u8> {
        let mut out = vec![0u8; 0x20];
        out[0] = Format::I8 as u8;
        out[2..4].copy_from_slice(&8u16.to_le_bytes());
        out[4..6].copy_from_slice(&8u16.to_le_bytes());
        out[0x18] = 1;
        out[0x1C..0x20].copy_from_slice(&0x20u32.to_le_bytes());
        out.extend(vec![texel; 64]);
        out
    }

    #[test]
    fn reads_textures_of_swapped_archives_once() {
        let dir = tempfile::tempdir().unwrap();
        let romfs = dir.path().join("romfs");
        fs::create_dir_all(romfs.join("ObjectData")).unwrap();
        fs::create_dir_all(romfs.join("data").join("texture_replace")).unwrap();
        let a = swapped_bti(10);
        let b = swapped_bti(20);
        fs::write(romfs.join("ObjectData").join("One.arc"), swapped_archive(&[("a.bti", &a), ("notes.txt", b"x")])).unwrap();
        // The same texture again, and another.
        fs::write(romfs.join("ObjectData").join("Two.arc"), swapped_archive(&[("a.bti", &a), ("b.bti", &b)])).unwrap();
        // Not an archive: passed over.
        fs::write(romfs.join("ObjectData").join("Three.arc"), b"Yaz1").unwrap();
        // Under data/: not read.
        fs::write(romfs.join("data").join("Four.arc"), swapped_archive(&[("c.bti", &swapped_bti(30))])).unwrap();
        let mut calls = 0;
        let found = wii_textures(&romfs, &mut |_, _| calls += 1).unwrap();
        assert_eq!(calls, 3);
        let origins: Vec<&str> = found.iter().map(|t| t.origin.as_str()).collect();
        assert_eq!(origins, ["ObjectData/One.arc:a.bti", "ObjectData/Two.arc:b.bti"]);
        assert_eq!(found[0].rgba().unwrap()[0], [10, 10, 10, 10]);
        assert_eq!(found[0].dolphin_stem(), format!("tex1_8x8_{:016x}_1", texture::xxh64(&[10u8; 64])));
        assert_eq!(romfs_of(&romfs.join("data")), romfs);
    }

    #[test]
    fn reads_a_swapped_tpl_with_its_palette() {
        // One 8x8 C4 image, texels all index 1, and an RGB565 palette of two entries (pure red second).
        let mut tpl = Vec::new();
        tpl.extend(TPL_MAGIC.to_le_bytes());
        tpl.extend(1u32.to_le_bytes());
        tpl.extend(12u32.to_le_bytes());
        tpl.extend(20u32.to_le_bytes()); // image header
        tpl.extend(56u32.to_le_bytes()); // palette header
        tpl.extend(8u16.to_le_bytes()); // height
        tpl.extend(8u16.to_le_bytes()); // width
        tpl.extend((Format::C4 as u32).to_le_bytes());
        tpl.extend(68u32.to_le_bytes()); // texels
        tpl.extend([0u8; 24]);
        tpl.extend(2u16.to_le_bytes());
        tpl.extend([0u8; 2]);
        tpl.extend((PaletteFormat::Rgb565 as u32).to_le_bytes());
        tpl.extend(100u32.to_le_bytes()); // palette entries
        assert_eq!(tpl.len(), 68);
        tpl.extend([0x11u8; 32]);
        tpl.extend([0x00, 0x00, 0xF8, 0x00]);
        let mut out = Vec::new();
        tpl_textures(&tpl, "x.tpl", &mut out);
        assert_eq!(out.len(), 1);
        assert_eq!(out[0].rgba().unwrap()[0], [0xFF, 0, 0, 0xFF]);
        assert!(out[0].dolphin_stem().ends_with("_8"));
        assert_ne!(out[0].palette_hash(), 0);
    }
}
