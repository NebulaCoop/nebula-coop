//! Which of the Switch release's HD pictures (switch_textures.rs) replaces which Wii texture (switch_wii.rs), and the
//! texture pack that makes of them: a folder the game loads as a texture-only mod, its files named as a Dolphin pack
//! names them, so the game's own conversion (runtime/include/galaxy/dolphin_pack.h) finds each texture whichever disc
//! the player imported. The pictures are copied as they are, from the player's own files, on the player's own computer.
//!
//! The release names each picture by a 64-bit key made from the Wii texture, and how the key is made is not known. So
//! for now the pictures are matched by what they show (PictureMatcher): each Wii texture is compared with the pictures of
//! its shape, small first, then the closest few at the texture's own size (at most COMPARE_MAX across), and one that is
//! close and clearly closer than any other is taken. A Matcher that knew the key would give each texture its picture at
//! once; the rest of this file does not change for it.
//!
//! A hand-checked list (data/switch_textures.tsv, and any list the player gives) names a picture for a texture, or none,
//! by the texture's Dolphin name and the picture's number only, and wins over the matcher. The review page lists the
//! textures that came close without being taken, with the line to add to the list for each.

use crate::switch_textures::{png_size, Place, SwitchTextures};
use crate::cook::texture::xxh64;
use crate::switch_wii::WiiTexture;
use anyhow::{bail, Context, Result};
use std::collections::{BTreeMap, HashMap};
use std::fmt::Write as _;
use std::fs;
use std::path::Path;
use std::sync::atomic::{AtomicUsize, Ordering};
use std::sync::Mutex;

/// The side of the pictures compared first.
const THUMB: u32 = 16;
/// The largest side a texture and its candidates are compared at.
const COMPARE_MAX: u32 = 64;
/// How many of the closest pictures are compared at the texture's own size.
const CANDIDATES: usize = 6;
/// A texture smaller than this on either side is not matched: too little shows to tell pictures apart.
const MIN_SIDE: u32 = 8;
/// A picture is taken at most this far off (a mean difference, in 255ths of a channel)...
pub const ACCEPT: f32 = 5.0;
/// ...and when the next picture is at least twice as far, and this much more.
pub const MARGIN: f32 = 1.0;
/// The review page lists textures not taken whose closest picture is this close.
const REVIEW_MAX: f32 = 20.0;
/// And at most this many.
const REVIEW_ROWS: usize = 400;
/// The file a made pack keeps its record in; a folder with it is one this module made and may write again.
pub const RECORD: &str = "switch-textures.tsv";

/// A picture of a texture compared: its key and how far off it is.
#[derive(Clone, Copy, Debug, PartialEq)]
pub struct Candidate {
    pub key: u64,
    pub score: f32,
}

/// What a Matcher says of one texture: its candidates, closest first, one each key.
#[derive(Clone, Debug, Default, PartialEq)]
pub struct Judged {
    pub candidates: Vec<Candidate>,
}

impl Judged {
    /// The key taken: the closest candidate when it is close and clearly closest.
    pub fn taken(&self) -> Option<u64> {
        let best = self.candidates.first()?;
        let clear = self.candidates.get(1).is_none_or(|next| next.score >= 2.0 * best.score + MARGIN);
        (best.score <= ACCEPT && clear).then_some(best.key)
    }
}

/// Finds, for each Wii texture, which of the release's pictures may replace it.
pub trait Matcher {
    /// One Judged each texture, in order. `progress(step, done, total)` may be called from any thread.
    fn judge(&self, wii: &[WiiTexture], hd: &SwitchTextures, progress: &(dyn Fn(&str, usize, usize) + Sync)) -> Result<Vec<Judged>>;
}

/// An RGBA picture, rows top first.
#[derive(Clone, Debug, PartialEq)]
pub struct Rgba {
    pub width: u32,
    pub height: u32,
    pub texels: Vec<[u8; 4]>,
}

impl Rgba {
    /// The picture made smaller to `width` x `height`, each texel the mean of the ones it covers.
    pub fn shrink(&self, width: u32, height: u32) -> Rgba {
        let (sw, sh) = (self.width as usize, self.height as usize);
        let (dw, dh) = (width as usize, height as usize);
        let mut texels = Vec::with_capacity(dw * dh);
        for y in 0..dh {
            let (y0, y1) = (y * sh / dh, ((y + 1) * sh / dh).max(y * sh / dh + 1).min(sh));
            for x in 0..dw {
                let (x0, x1) = (x * sw / dw, ((x + 1) * sw / dw).max(x * sw / dw + 1).min(sw));
                let mut sum = [0u32; 4];
                for row in y0..y1 {
                    for t in &self.texels[row * sw + x0..row * sw + x1] {
                        for c in 0..4 {
                            sum[c] += u32::from(t[c]);
                        }
                    }
                }
                let n = ((y1 - y0) * (x1 - x0)) as u32;
                texels.push(sum.map(|s| ((s + n / 2) / n) as u8));
            }
        }
        Rgba { width, height, texels }
    }
}

/// How far two pictures of one size are apart: the mean over texels of their alpha difference and their colour
/// difference weighted by how opaque they are, in 255ths.
pub fn distance(a: &[[u8; 4]], b: &[[u8; 4]]) -> f32 {
    let mut sum = 0f64;
    for (p, q) in a.iter().zip(b) {
        let alpha = (f64::from(p[3]) - f64::from(q[3])).abs();
        let weight = f64::from(p[3].max(q[3])) / 255.0;
        let colour = (0..3).map(|c| (f64::from(p[c]) - f64::from(q[c])).abs()).sum::<f64>() / 3.0 * weight;
        sum += (colour * 3.0 + alpha) / 4.0;
    }
    (sum / a.len().max(1) as f64) as f32
}

/// A PNG as RGBA.
pub fn decode_png(bytes: &[u8]) -> Result<Rgba> {
    let mut decoder = png::Decoder::new(std::io::Cursor::new(bytes));
    decoder.set_transformations(png::Transformations::EXPAND | png::Transformations::STRIP_16 | png::Transformations::ALPHA);
    let mut reader = decoder.read_info().context("the PNG can't be read")?;
    let (width, height) = reader.info().size();
    if width == 0 || height == 0 || width > 8192 || height > 8192 {
        bail!("a {width}x{height} PNG");
    }
    let mut pixels = vec![0u8; reader.output_buffer_size().context("the PNG is too big")?];
    let info = reader.next_frame(&mut pixels).context("the PNG can't be read")?;
    let pixels = &pixels[..info.buffer_size()];
    let texels: Vec<[u8; 4]> = match info.color_type {
        png::ColorType::Rgba => pixels.chunks_exact(4).map(|p| [p[0], p[1], p[2], p[3]]).collect(),
        png::ColorType::GrayscaleAlpha => pixels.chunks_exact(2).map(|p| [p[0], p[0], p[0], p[1]]).collect(),
        other => bail!("a PNG of {other:?}"),
    };
    Ok(Rgba { width: info.width, height: info.height, texels })
}

/// A PNG of an RGBA picture.
pub fn encode_png(picture: &Rgba) -> Vec<u8> {
    let mut out = Vec::new();
    {
        let mut encoder = png::Encoder::new(&mut out, picture.width, picture.height);
        encoder.set_color(png::ColorType::Rgba);
        let bytes: Vec<u8> = picture.texels.iter().flatten().copied().collect();
        encoder.write_header().and_then(|mut w| w.write_image_data(&bytes)).expect("a PNG written to memory");
    }
    out
}

/// The size a `width` x `height` picture is compared at: at most COMPARE_MAX on its longer side, its shape kept.
fn compare_size(width: u32, height: u32) -> (u32, u32) {
    let long = width.max(height);
    if long <= COMPARE_MAX {
        return (width, height);
    }
    ((width * COMPARE_MAX / long).max(1), (height * COMPARE_MAX / long).max(1))
}

/// A shape as the smallest whole ratio.
fn shape(width: u32, height: u32) -> (u32, u32) {
    let (mut a, mut b) = (width, height);
    while b != 0 {
        (a, b) = (b, a % b);
    }
    (width / a.max(1), height / a.max(1))
}

/// `work(i)` for every i below `count`, on every processor; the results in order.
fn each<R: Send>(count: usize, work: impl Fn(usize) -> R + Sync) -> Vec<R> {
    let threads = std::thread::available_parallelism().map_or(4, |n| n.get()).min(count.max(1));
    let next = AtomicUsize::new(0);
    let results: Mutex<Vec<Option<R>>> = Mutex::new((0..count).map(|_| None).collect());
    std::thread::scope(|scope| {
        for _ in 0..threads {
            scope.spawn(|| loop {
                let i = next.fetch_add(1, Ordering::Relaxed);
                if i >= count {
                    break;
                }
                let r = work(i);
                results.lock().unwrap()[i] = Some(r);
            });
        }
    });
    results.into_inner().unwrap().into_iter().map(|r| r.expect("every item worked")).collect()
}

/// Matching by what the pictures show (this file's head).
pub struct PictureMatcher;

/// A level-0 picture as first compared.
struct Seen {
    key: u64,
    /// The XXH64 of the PNG's bytes: pictures of other keys with the same bytes are one candidate.
    same: u64,
    picture: usize,
    width: u32,
    height: u32,
    thumb: Vec<[u8; 4]>,
}

impl Matcher for PictureMatcher {
    fn judge(&self, wii: &[WiiTexture], hd: &SwitchTextures, progress: &(dyn Fn(&str, usize, usize) + Sync)) -> Result<Vec<Judged>> {
        // The release's level-0 pictures, small. A picture that does not read is left out.
        let firsts: Vec<usize> = (0..hd.pictures.len()).filter(|&i| hd.pictures[i].level == 0).collect();
        let done = AtomicUsize::new(0);
        let seen: Vec<Option<Seen>> = each(firsts.len(), |n| {
            let picture = firsts[n];
            let read = hd.picture(&hd.pictures[picture]).and_then(|bytes| Ok((xxh64(&bytes), decode_png(&bytes)?))).ok();
            progress("Reading the HD pictures", done.fetch_add(1, Ordering::Relaxed) + 1, firsts.len());
            read.map(|(same, rgba)| Seen {
                key: hd.pictures[picture].key,
                same,
                picture,
                width: rgba.width,
                height: rgba.height,
                thumb: rgba.shrink(THUMB, THUMB).texels,
            })
        });
        // The same picture under two keys is one candidate (the first key's), so neither hides the other's match.
        let mut by_shape: HashMap<(u32, u32), Vec<&Seen>> = HashMap::new();
        let mut same = std::collections::HashSet::new();
        for s in seen.iter().flatten().filter(|s| same.insert(s.same)) {
            by_shape.entry(shape(s.width, s.height)).or_default().push(s);
        }
        // The Wii textures at their compared size, and the closest pictures of their shape, small.
        let done = AtomicUsize::new(0);
        let wii_small: Vec<Option<(Rgba, Vec<usize>)>> = each(wii.len(), |n| {
            let texture = &wii[n];
            progress("Comparing the textures", done.fetch_add(1, Ordering::Relaxed) + 1, wii.len());
            if texture.width < MIN_SIDE || texture.height < MIN_SIDE {
                return None;
            }
            let full = Rgba { width: texture.width, height: texture.height, texels: texture.rgba().ok()? };
            let (cw, ch) = compare_size(texture.width, texture.height);
            let small = full.shrink(cw, ch);
            let thumb = small.shrink(THUMB, THUMB);
            let mut near: Vec<(f32, u64, usize)> = by_shape
                .get(&shape(texture.width, texture.height))?
                .iter()
                .filter(|s| s.width >= texture.width)
                .map(|s| (distance(&thumb.texels, &s.thumb), s.key, s.picture))
                .collect();
            near.sort_by(|a, b| a.0.total_cmp(&b.0));
            let mut keys = Vec::new();
            let mut pictures = Vec::new();
            for (_, key, picture) in near {
                if !keys.contains(&key) {
                    keys.push(key);
                    pictures.push(picture);
                    if pictures.len() == CANDIDATES {
                        break;
                    }
                }
            }
            Some((small, pictures))
        });
        // Each candidate picture read once, at every size it is compared at.
        let mut wanted: BTreeMap<usize, Vec<usize>> = BTreeMap::new();
        for (n, entry) in wii_small.iter().enumerate() {
            for &picture in entry.iter().flat_map(|(_, p)| p) {
                wanted.entry(picture).or_default().push(n);
            }
        }
        let wanted: Vec<(usize, Vec<usize>)> = wanted.into_iter().collect();
        let done = AtomicUsize::new(0);
        let scores: Vec<Vec<(usize, Candidate)>> = each(wanted.len(), |n| {
            let (picture, textures) = &wanted[n];
            progress("Matching the textures", done.fetch_add(1, Ordering::Relaxed) + 1, wanted.len());
            let Ok(rgba) = hd.picture(&hd.pictures[*picture]).and_then(|bytes| decode_png(&bytes)) else { return Vec::new() };
            let mut sizes: HashMap<(u32, u32), Rgba> = HashMap::new();
            textures
                .iter()
                .filter_map(|&t| {
                    let (small, _) = wii_small[t].as_ref()?;
                    let theirs = sizes.entry((small.width, small.height)).or_insert_with(|| rgba.shrink(small.width, small.height));
                    Some((t, Candidate { key: hd.pictures[*picture].key, score: distance(&small.texels, &theirs.texels) }))
                })
                .collect()
        });
        let mut judged = vec![Judged::default(); wii.len()];
        for (t, candidate) in scores.into_iter().flatten() {
            judged[t].candidates.push(candidate);
        }
        for j in &mut judged {
            j.candidates.sort_by(|a, b| a.score.total_cmp(&b.score));
        }
        Ok(judged)
    }
}

/// A hand-checked list: a texture's Dolphin name, and the key of its picture or None for none.
pub fn parse_list(text: &str) -> Result<HashMap<String, Option<u64>>> {
    let mut out = HashMap::new();
    for (n, line) in text.lines().enumerate() {
        let line = line.trim_end_matches('\r');
        if line.trim().is_empty() || line.starts_with('#') {
            continue;
        }
        let Some((stem, value)) = line.split_once('\t') else { bail!("line {}: no tab between the texture and its picture", n + 1) };
        if !stem.starts_with("tex1_") {
            bail!("line {}: {stem} is not a Dolphin texture name", n + 1);
        }
        let value = value.trim();
        let key = if value == "-" { None } else { Some(value.parse::<u64>().with_context(|| format!("line {}: {value} is not a picture's number", n + 1))?) };
        out.insert(stem.to_string(), key);
    }
    Ok(out)
}

/// The list kept with the importer.
pub const KEPT_LIST: &str = include_str!("../data/switch_textures.tsv");

/// How a texture's picture was found.
#[derive(Clone, Copy, Debug, PartialEq, Eq)]
pub enum How {
    Matched,
    Listed,
}

/// A texture given its picture.
#[derive(Clone, Debug, PartialEq)]
pub struct Given {
    pub texture: usize,
    pub key: u64,
    pub how: How,
    pub score: Option<f32>,
}

/// For each picture, the texture it is closest to of those it was compared with (the first on a tie).
fn closest_texture(judged: &[Judged]) -> HashMap<u64, (f32, usize)> {
    let mut out: HashMap<u64, (f32, usize)> = HashMap::new();
    for (n, j) in judged.iter().enumerate() {
        for c in &j.candidates {
            let entry = out.entry(c.key).or_insert((c.score, n));
            if c.score < entry.0 {
                *entry = (c.score, n);
            }
        }
    }
    out
}

/// The matcher's judgement with the list's lines over it. A texture takes its closest picture when that picture is
/// clearly closest (Judged::taken), or when it is close and the two are each other's closest: a picture of another
/// texture much like it (another Toad's face) is then the next closest without being a rival.
pub fn decide(wii: &[WiiTexture], judged: &[Judged], list: &HashMap<String, Option<u64>>) -> Vec<Given> {
    let closest = closest_texture(judged);
    let mut out = Vec::new();
    for (n, (texture, j)) in wii.iter().zip(judged).enumerate() {
        match list.get(&texture.dolphin_stem()) {
            Some(Some(key)) => out.push(Given { texture: n, key: *key, how: How::Listed, score: None }),
            Some(None) => {}
            None => {
                let mutual = j.candidates.first().filter(|best| best.score <= ACCEPT && closest.get(&best.key).is_some_and(|&(_, t)| t == n));
                if let Some(key) = j.taken().or(mutual.map(|best| best.key)) {
                    out.push(Given { texture: n, key, how: How::Matched, score: j.candidates.first().map(|c| c.score) });
                }
            }
        }
    }
    out
}

/// The pictures of one key, level by level: a set's levels (one for every language but the player's would be more:
/// a set of no language first, then en-US, then any), else the loose picture.
fn levels_of(hd: &SwitchTextures, key: u64) -> Vec<(u8, usize)> {
    let rank = |picture: usize| match &hd.pictures[picture].place {
        Place::Archive { set, .. } => match hd.sets[*set].language() {
            None => 0,
            Some("en-US") => 1,
            Some(_) => 2,
        },
        Place::File(_) => 3,
    };
    let mut of_key: Vec<usize> = (0..hd.pictures.len()).filter(|&p| hd.pictures[p].key == key).collect();
    of_key.sort_by_key(|&p| (rank(p), hd.pictures[p].level));
    let Some(&first) = of_key.first() else { return Vec::new() };
    let set_of = |p: usize| match hd.pictures[p].place {
        Place::Archive { set, .. } => Some(set),
        Place::File(_) => None,
    };
    of_key.into_iter().filter(|&p| set_of(p) == set_of(first)).map(|p| (hd.pictures[p].level, p)).collect()
}

/// What write_pack made.
#[derive(Debug, Default, PartialEq)]
pub struct Made {
    pub textures: usize,
    pub files: usize,
}

/// Writes the pack: <folder>/textures/<Dolphin name>[_mip<n>].png for every texture given its picture, and the record
/// (RECORD) of what each is. A folder that holds anything but what this made before is refused, so nothing of the
/// player's is written over.
pub fn write_pack(folder: &Path, wii: &[WiiTexture], hd: &SwitchTextures, given: &[Given]) -> Result<Made> {
    if folder.exists() {
        let empty = fs::read_dir(folder)?.next().is_none();
        if !empty && !folder.join(RECORD).is_file() {
            bail!("{} holds files this did not make: choose an empty folder", folder.display());
        }
        for made in ["textures", "movies"] {
            let made = folder.join(made);
            if made.exists() {
                fs::remove_dir_all(&made).with_context(|| made.display().to_string())?;
            }
        }
    }
    let textures = folder.join("textures");
    fs::create_dir_all(&textures).with_context(|| textures.display().to_string())?;
    let mut record = String::from("# texture\tpicture\thow\tscore\tfound in\n");
    let mut made = Made::default();
    for g in given {
        let texture = &wii[g.texture];
        let stem = texture.dolphin_stem();
        let levels = levels_of(hd, g.key);
        if levels.is_empty() {
            continue;
        }
        for (level, picture) in levels {
            let bytes = hd.picture(&hd.pictures[picture])?;
            let name = if level == 0 { format!("{stem}.png") } else { format!("{stem}_mip{level}.png") };
            fs::write(textures.join(&name), bytes).with_context(|| name.clone())?;
            made.files += 1;
        }
        made.textures += 1;
        let how = match g.how {
            How::Matched => "matched",
            How::Listed => "listed",
        };
        let score = g.score.map_or(String::new(), |s| format!("{s:.2}"));
        let _ = writeln!(record, "{stem}\t{}\t{how}\t{score}\t{}", g.key, texture.origin);
    }
    fs::write(folder.join(RECORD), record)?;
    Ok(made)
}

/// Where the release keeps its HD cutscenes, under the romfs data folder: one VP9 .webm each, named as the disc's movie
/// it replaces (PrologueA.webm for MovieData/PrologueA.thp).
pub const MOVIES: [&str; 3] = ["video_replace", "MarioGalaxy", "MovieData"];

/// Copies the release's HD cutscenes into <folder>/movies, where the game takes a mod's replacement movies by their
/// names (runtime/src/render/movie_playback.cpp). Windows plays them as they are (with its VP9 decoder); the other
/// systems play only .nmov. Call after write_pack, which made the folder; `progress(done, total)` counts bytes. A
/// release without the cutscenes gives 0.
pub fn copy_movies(data: &Path, folder: &Path, progress: &mut dyn FnMut(u64, u64)) -> Result<usize> {
    let from = MOVIES.iter().fold(data.to_path_buf(), |path, part| path.join(part));
    let Ok(entries) = fs::read_dir(&from) else { return Ok(0) };
    let mut files: Vec<(std::path::PathBuf, u64)> = entries
        .flatten()
        .filter(|e| e.file_type().is_ok_and(|t| t.is_file()))
        .map(|e| e.path())
        .filter(|p| p.extension().is_some_and(|x| x.eq_ignore_ascii_case("webm")))
        .filter_map(|p| {
            let len = fs::metadata(&p).ok()?.len();
            Some((p, len))
        })
        .collect();
    files.sort();
    if files.is_empty() {
        return Ok(0);
    }
    let movies = folder.join("movies");
    fs::create_dir_all(&movies).with_context(|| movies.display().to_string())?;
    let total: u64 = files.iter().map(|(_, len)| len).sum();
    let mut done = 0;
    progress(0, total);
    for (path, len) in &files {
        let name = path.file_name().expect("a file read from a folder has a name");
        fs::copy(path, movies.join(name)).with_context(|| path.display().to_string())?;
        done += len;
        progress(done, total);
    }
    Ok(files.len())
}

fn escape(text: &str) -> String {
    text.replace('&', "&amp;").replace('<', "&lt;").replace('>', "&gt;").replace('"', "&quot;").replace('\'', "&#39;")
}

/// Writes the review page: <folder>/index.html and its pictures (<folder>/pictures), for the textures not given a
/// picture whose closest candidate is within REVIEW_MAX, closest first. Pictures are made from the player's own files
/// and stay in that folder.
pub fn write_review(folder: &Path, wii: &[WiiTexture], hd: &SwitchTextures, judged: &[Judged], given: &[Given]) -> Result<usize> {
    let pictures = folder.join("pictures");
    fs::create_dir_all(&pictures).with_context(|| pictures.display().to_string())?;
    let given_textures: std::collections::HashSet<usize> = given.iter().map(|g| g.texture).collect();
    let mut rows: Vec<usize> = (0..wii.len())
        .filter(|n| !given_textures.contains(n) && judged[*n].candidates.first().is_some_and(|c| c.score <= REVIEW_MAX))
        .collect();
    rows.sort_by(|a, b| judged[*a].candidates[0].score.total_cmp(&judged[*b].candidates[0].score));
    rows.truncate(REVIEW_ROWS);
    let mut keys_shown = std::collections::BTreeSet::new();
    let mut html = String::from(
        "<!DOCTYPE html><html><head><meta charset=\"utf-8\"><title>Switch HD textures to check</title><style>\
         body{font:14px system-ui,sans-serif;background:#111;color:#eee;margin:24px}\
         table{border-collapse:collapse}td{padding:6px;border-top:1px solid #333;vertical-align:top}\
         img{width:96px;height:96px;object-fit:contain;background:repeating-conic-gradient(#444 0 25%,#222 0 50%) 0 0/16px 16px}\
         code{font-size:12px;user-select:all;color:#9cf}.s{color:#aaa;font-size:12px}</style></head><body>\
         <h1>Switch HD textures to check</h1><p>Each row is a Wii texture that came close to a Switch picture without being \
         taken. When one of the pictures is the texture, copy its line into data/switch_textures.tsv (or your own list).</p><table>",
    );
    for n in &rows {
        let texture = &wii[*n];
        let stem = texture.dolphin_stem();
        let own = format!("pictures/{stem}.png");
        if let Ok(texels) = texture.rgba() {
            fs::write(folder.join(&own), encode_png(&Rgba { width: texture.width, height: texture.height, texels }))?;
        }
        let _ = write!(
            html,
            "<tr><td><img src=\"{}\" alt=\"\"><div class=\"s\">{}<br>{}x{}</div></td>",
            escape(&own),
            escape(&texture.origin),
            texture.width,
            texture.height
        );
        for c in judged[*n].candidates.iter().take(3) {
            let file = format!("pictures/{}.png", c.key);
            if keys_shown.insert(c.key) {
                if let Some(&(_, picture)) = levels_of(hd, c.key).first() {
                    if let Ok(rgba) = hd.picture(&hd.pictures[picture]).and_then(|b| decode_png(&b)) {
                        let (w, h) = (rgba.width.min(192), rgba.height * rgba.width.min(192) / rgba.width);
                        fs::write(folder.join(&file), encode_png(&rgba.shrink(w, h.max(1))))?;
                    }
                }
            }
            let _ = write!(
                html,
                "<td><img src=\"{}\" alt=\"\"><div class=\"s\">off by {:.1}</div><code>{}\t{}</code></td>",
                escape(&file),
                c.score,
                escape(&stem),
                c.key
            );
        }
        let _ = write!(html, "<td><code>{}\t-</code><div class=\"s\">none of these</div></td></tr>", escape(&stem));
    }
    html += "</table></body></html>\n";
    fs::write(folder.join("index.html"), html)?;
    Ok(rows.len())
}

/// The size of a picture as its PNG header says, for a report.
pub fn picture_size(hd: &SwitchTextures, picture: usize) -> Option<(u32, u32)> {
    png_size(&hd.picture(&hd.pictures[picture]).ok()?)
}

#[cfg(test)]
mod tests {
    use super::*;
    use crate::cook::texture::Format;

    /// An 8x8 RGBA8 Wii texture of `texels` (row by row), its tiles as the Wii lays them out.
    fn rgba8_texture(origin: &str, width: u32, height: u32, texel: impl Fn(u32, u32) -> [u8; 4]) -> WiiTexture {
        let mut level0 = Vec::new();
        for ty in (0..height).step_by(4) {
            for tx in (0..width).step_by(4) {
                let (mut ar, mut gb) = (Vec::new(), Vec::new());
                for y in 0..4 {
                    for x in 0..4 {
                        let [r, g, b, a] = texel(tx + x, ty + y);
                        ar.extend([a, r]);
                        gb.extend([g, b]);
                    }
                }
                level0.extend(ar);
                level0.extend(gb);
            }
        }
        WiiTexture { origin: origin.into(), format: Format::Rgba8, width, height, level0, palette: None }
    }

    fn picture(width: u32, height: u32, texel: impl Fn(u32, u32) -> [u8; 4]) -> Vec<u8> {
        let texels = (0..height).flat_map(|y| (0..width).map(move |x| (x, y))).map(|(x, y)| texel(x, y)).collect();
        encode_png(&Rgba { width, height, texels })
    }

    fn gradient(x: u32, y: u32) -> [u8; 4] {
        [(x * 16) as u8, (y * 16) as u8, 128, 255]
    }

    fn stripes(x: u32, _: u32) -> [u8; 4] {
        if x % 2 == 0 { [255, 255, 255, 255] } else { [0, 0, 0, 255] }
    }

    /// A romfs data folder of loose pictures.
    fn folder(pictures: &[(u64, Vec<u8>)]) -> (tempfile::TempDir, SwitchTextures) {
        let dir = tempfile::tempdir().unwrap();
        let loose = dir.path().join("data").join("ondemand_texture_replace").join("MarioGalaxy");
        fs::create_dir_all(&loose).unwrap();
        for (key, bytes) in pictures {
            fs::write(loose.join(format!("{key}.png")), bytes).unwrap();
        }
        let hd = SwitchTextures::open(dir.path()).unwrap();
        (dir, hd)
    }

    #[test]
    fn shrinks_by_means() {
        let p = Rgba { width: 2, height: 2, texels: vec![[0, 0, 0, 0], [100, 0, 0, 0], [0, 0, 0, 0], [100, 0, 0, 0]] };
        assert_eq!(p.shrink(1, 1).texels, vec![[50, 0, 0, 0]]);
        assert_eq!(p.shrink(2, 1).texels, vec![[0, 0, 0, 0], [100, 0, 0, 0]]);
        assert_eq!(distance(&[[10, 10, 10, 255]], &[[20, 20, 20, 255]]), 7.5);
        // Clear texels' colours do not count.
        assert_eq!(distance(&[[0, 0, 0, 0]], &[[200, 200, 200, 0]]), 0.0);
        assert_eq!(shape(64, 128), (1, 2));
        assert_eq!(compare_size(256, 128), (64, 32));
    }

    #[test]
    fn matches_the_upscaled_picture_and_writes_the_pack() {
        let wii = vec![
            rgba8_texture("ObjectData/A.arc:a.bdl#0", 16, 16, gradient),
            rgba8_texture("ObjectData/A.arc:a.bdl#1", 16, 16, stripes),
            // Too small to match.
            rgba8_texture("ObjectData/A.arc:a.bdl#2", 4, 4, gradient),
        ];
        // The gradient and the stripes at twice the size, and a picture of another shape.
        let (dir, hd) = folder(&[
            (11, picture(32, 32, |x, y| gradient(x / 2, y / 2))),
            (22, picture(32, 32, |x, y| stripes(x / 2, y / 2))),
            (33, picture(32, 16, |x, y| gradient(x / 2, y))),
            // The gradient again under another key: one candidate, not a tie.
            (44, picture(32, 32, |x, y| gradient(x / 2, y / 2))),
        ]);
        let judged = PictureMatcher.judge(&wii, &hd, &|_, _, _| {}).unwrap();
        assert_eq!(judged[0].taken(), Some(11));
        assert_eq!(judged[1].taken(), Some(22));
        assert!(judged[2].candidates.is_empty());
        assert!(judged[0].candidates.iter().all(|c| c.key != 33), "a picture of another shape is not a candidate");

        // The list wins: the stripes refused, the small one given a picture.
        let list = parse_list(&format!("# a note\n{}\t-\n{}\t33\n", wii[1].dolphin_stem(), wii[2].dolphin_stem())).unwrap();
        let given = decide(&wii, &judged, &list);
        assert_eq!(given.iter().map(|g| (g.texture, g.key, g.how)).collect::<Vec<_>>(), [(0, 11, How::Matched), (2, 33, How::Listed)]);

        let out = dir.path().join("mod");
        assert_eq!(write_pack(&out, &wii, &hd, &given).unwrap(), Made { textures: 2, files: 2 });
        let written = fs::read(out.join("textures").join(format!("{}.png", wii[0].dolphin_stem()))).unwrap();
        assert_eq!(written, hd.picture(&hd.pictures[0]).unwrap());
        let record = fs::read_to_string(out.join(RECORD)).unwrap();
        assert!(record.contains(&format!("{}\t11\tmatched\t", wii[0].dolphin_stem())), "{record}");
        // Written again over its own pack; refused over anything else.
        assert_eq!(write_pack(&out, &wii, &hd, &given[..1]).unwrap().textures, 1);
        assert_eq!(fs::read_dir(out.join("textures")).unwrap().count(), 1);
        let theirs = dir.path().join("theirs");
        fs::create_dir_all(&theirs).unwrap();
        fs::write(theirs.join("save.dat"), b"x").unwrap();
        assert!(write_pack(&theirs, &wii, &hd, &given).is_err());

        let review = dir.path().join("review");
        let rows = write_review(&review, &wii, &hd, &judged, &given).unwrap();
        // The refused stripes came close without being given a picture.
        assert_eq!(rows, 1);
        let html = fs::read_to_string(review.join("index.html")).unwrap();
        assert!(html.contains(&format!("{}\t22", wii[1].dolphin_stem())));
        assert!(review.join("pictures").join("22.png").is_file());
    }

    #[test]
    fn takes_a_close_picture_that_is_closest_to_it_too() {
        let wii = vec![
            rgba8_texture("a#0", 16, 16, gradient),
            rgba8_texture("a#1", 16, 16, |x, y| gradient(y, x)),
            rgba8_texture("a#2", 16, 16, stripes),
        ];
        let c = |key, score| Candidate { key, score };
        let judged = vec![
            // Close to two pictures, but picture 1 is closest to it and picture 2 to texture 1: each takes its own.
            Judged { candidates: vec![c(1, 3.0), c(2, 4.0)] },
            Judged { candidates: vec![c(2, 2.0), c(1, 3.5)] },
            // Its closest picture is closer to texture 0: not taken.
            Judged { candidates: vec![c(1, 4.0), c(3, 5.0)] },
        ];
        let given = decide(&wii, &judged, &HashMap::new());
        assert_eq!(given.iter().map(|g| (g.texture, g.key)).collect::<Vec<_>>(), [(0, 1), (1, 2)]);
    }

    #[test]
    fn copies_the_cutscenes_into_the_pack() {
        let (dir, hd) = folder(&[(11, picture(8, 8, gradient))]);
        let pack = dir.path().join("mod");
        write_pack(&pack, &[], &hd, &[]).unwrap();
        // None in the release: nothing to copy.
        assert_eq!(copy_movies(&hd.data, &pack, &mut |_, _| {}).unwrap(), 0);
        assert!(!pack.join("movies").exists());
        let movies = MOVIES.iter().fold(hd.data.clone(), |path, part| path.join(part));
        fs::create_dir_all(&movies).unwrap();
        fs::write(movies.join("PrologueA.webm"), b"prologue").unwrap();
        fs::write(movies.join("EndingB.WEBM"), b"ending").unwrap();
        fs::write(movies.join("notes.txt"), b"not a movie").unwrap();
        let mut seen = Vec::new();
        assert_eq!(copy_movies(&hd.data, &pack, &mut |done, total| seen.push((done, total))).unwrap(), 2);
        assert_eq!(fs::read(pack.join("movies").join("PrologueA.webm")).unwrap(), b"prologue");
        assert!(pack.join("movies").join("EndingB.WEBM").is_file() && !pack.join("movies").join("notes.txt").exists());
        assert_eq!(seen.last(), Some(&(14, 14)));
        // Written again: the pack's movies are made afresh.
        fs::write(pack.join("movies").join("Old.webm"), b"old").unwrap();
        write_pack(&pack, &[], &hd, &[]).unwrap();
        assert!(!pack.join("movies").exists());
    }

    #[test]
    fn takes_only_a_clear_winner() {
        let close = |score| Candidate { key: 1, score };
        let next = |score| Candidate { key: 2, score };
        assert_eq!(Judged { candidates: vec![close(1.0)] }.taken(), Some(1));
        assert_eq!(Judged { candidates: vec![close(1.0), next(3.0)] }.taken(), Some(1));
        assert_eq!(Judged { candidates: vec![close(1.0), next(2.5)] }.taken(), None);
        assert_eq!(Judged { candidates: vec![close(ACCEPT + 0.5)] }.taken(), None);
        assert_eq!(Judged::default().taken(), None);
    }

    #[test]
    fn reads_lists() {
        assert!(parse_list(KEPT_LIST).unwrap().is_empty());
        let list = parse_list("tex1_8x8_0123456789abcdef_1\t42\r\ntex1_8x8_fedcba9876543210_1\t-\n").unwrap();
        assert_eq!(list["tex1_8x8_0123456789abcdef_1"], Some(42));
        assert_eq!(list["tex1_8x8_fedcba9876543210_1"], None);
        assert!(parse_list("tex1_8x8_0123456789abcdef_1 42\n").is_err());
        assert!(parse_list("Kuribo/Body\t42\n").is_err());
        assert!(parse_list("tex1_8x8_0123456789abcdef_1\tforty\n").is_err());
    }
}
