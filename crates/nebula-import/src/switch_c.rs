//! `switch_assets` as C calls it for the game's Import folder (`include/nebula_switch.h`).

use crate::switch_assets::{data_folder, Dump};
use std::ffi::{c_char, c_void, CStr};
use std::fs::{self, File};
use std::io::{Read, Seek, SeekFrom, Write};
use std::panic::{catch_unwind, AssertUnwindSafe};
use std::path::{Path, PathBuf};

/// Given the bytes done and all there are; zero stops the conversion.
pub type NebulaSwitchProgress = unsafe extern "C" fn(context: *mut c_void, done: u64, total: u64) -> i32;

#[repr(C)]
#[derive(Default)]
pub struct NebulaSwitchReport {
    /// `size_of::<NebulaSwitchReport>()`.
    pub size: u32,
    /// Cutscenes in the dump, and those written.
    pub movies: u32,
    pub movies_written: u32,
    pub reserved: u32,
    pub pictures: u64,
    pub matched: u64,
    pub damaged: u64,
    pub files: u64,
    pub bytes: u64,
}

unsafe fn path_of(text: *const c_char) -> Option<PathBuf> {
    if text.is_null() {
        return None;
    }
    CStr::from_ptr(text).to_str().ok().filter(|t| !t.is_empty()).map(PathBuf::from)
}

unsafe fn say(words: &str, out: *mut c_char, size: u32) {
    if out.is_null() || size == 0 {
        return;
    }
    let mut end = words.len().min(size as usize - 1);
    while !words.is_char_boundary(end) {
        end -= 1;
    }
    std::ptr::copy_nonoverlapping(words.as_ptr(), out.cast::<u8>(), end);
    *out.add(end) = 0;
}

/// Whether `path` is, holds or is inside an extracted copy of the Switch version. Reads folder names only.
///
/// # Safety
/// `path` is null or a NUL-terminated string.
#[no_mangle]
pub unsafe extern "C" fn nebula_switch_find(path: *const c_char) -> i32 {
    let Some(path) = path_of(path) else { return 0 };
    catch_unwind(|| i32::from(data_folder(&path).is_some())).unwrap_or(0)
}

fn copy(from: &Path, to: &Path, moved: &mut dyn FnMut(u64) -> bool) -> anyhow::Result<u64> {
    let (mut input, mut output) = (File::open(from)?, File::create(to)?);
    let mut block = vec![0u8; 1 << 20];
    let mut all = 0;
    loop {
        let got = input.read(&mut block)?;
        if got == 0 {
            return Ok(all);
        }
        output.write_all(&block[..got])?;
        all += got as u64;
        if !moved(all) {
            anyhow::bail!("CANCELLED");
        }
    }
}

/// What becomes of the cutscenes (`nebula_switch_convert`'s `with_movies`).
#[derive(Clone, Copy, PartialEq, Eq, Debug)]
enum Movies {
    /// Left out.
    None,
    /// The `.webm` files as they are (Windows' own decoders play them).
    Copy,
    /// Each `.webm` cooked to a `.nmov` of its VP9 frames (the other systems' movie player decodes them with libvpx).
    Cook,
}

impl Movies {
    fn from_word(word: i32) -> Movies {
        match word {
            0 => Movies::None,
            2 => Movies::Cook,
            _ => Movies::Copy,
        }
    }
}

/// A cutscene cooked to `to` (`movie_cook::cook_vp9_webm`): the bytes written, or the error. Nothing is left at `to`
/// when the cook fails. `moved` hears the source's bytes done (by frames).
fn cook_movie(from: &Path, to: &Path, moved: &mut dyn FnMut(u64) -> bool) -> anyhow::Result<u64> {
    let bytes = fs::read(from)?;
    let name = from.file_name().and_then(|n| n.to_str()).unwrap_or("movie.webm").to_string();
    let source = bytes.len() as u64;
    let made = (|| -> anyhow::Result<u64> {
        let mut output = File::create(to)?;
        let mut put = |at: usize, data: &[u8]| -> anyhow::Result<()> {
            output.seek(SeekFrom::Start(at as u64))?;
            Ok(output.write_all(data)?)
        };
        crate::cook::movie_cook::cook_vp9_webm(&name, &bytes, &mut put, &mut |done, all| moved(source * done as u64 / all.max(1) as u64))?;
        output.sync_all()?;
        Ok(output.metadata()?.len())
    })();
    if made.is_err() {
        let _ = fs::remove_file(to);
    }
    made
}

fn convert(path: &Path, folder: &Path, movies_as: Movies, room: u64, report: &mut NebulaSwitchReport, progress: &mut dyn FnMut(u64, u64) -> bool) -> anyhow::Result<()> {
    let dump = Dump::open(path)?;
    let textures = dump.texture_bytes();
    let movie_bytes = if movies_as == Movies::None { 0 } else { dump.movie_bytes() };
    let total = textures + movie_bytes;
    // A cooked movie is its frames, a 32-byte alignment and a 16-byte table entry each: a few parts in a thousand more.
    let needs = total + if movies_as == Movies::Cook { movie_bytes / 64 } else { 0 };
    if needs > room {
        anyhow::bail!("NO ROOM");
    }
    let made = dump.textures(&folder.join("textures"), &mut |done| progress(done, total))?;
    (report.pictures, report.matched, report.damaged) = (made.pictures, made.matched, made.damaged);
    (report.files, report.bytes) = (made.files, made.bytes);
    report.movies = dump.movies.len() as u32;
    if movies_as != Movies::None && !dump.movies.is_empty() {
        let movies = folder.join("movies");
        fs::create_dir_all(&movies)?;
        let mut before = textures;
        for movie in &dump.movies {
            let Some(name) = movie.file_name() else { continue };
            let source = fs::metadata(movie).map_or(0, |m| m.len());
            let mut cancelled = false;
            let mut moved = |done: u64| {
                let going = progress(before + done, total);
                cancelled |= !going;
                going
            };
            let made = match movies_as {
                Movies::Cook => cook_movie(movie, &movies.join(Path::new(name).with_extension("nmov")), &mut moved),
                _ => copy(movie, &movies.join(name), &mut moved),
            };
            before += source;
            match made {
                Ok(size) => {
                    report.movies_written += 1;
                    report.files += 1;
                    report.bytes += size;
                }
                Err(_) if cancelled => anyhow::bail!("CANCELLED"),
                // A cutscene that cannot be cooked is left out (the disc's plays); the others still come.
                Err(error) if movies_as == Movies::Cook => eprintln!("[switch] {}: {error:#}", name.to_string_lossy()),
                Err(error) => return Err(error),
            }
        }
    }
    Ok(())
}

/// Writes the dump at `path` into `folder` as a mod's `textures/` and, asked for, `movies/` (`with_movies`: 1 the `.webm`
/// files, 2 each cooked to a VP9 `.nmov`, 0 none). Returns 1, or 0 with why in
/// `why`: "CANCELLED", "NO ROOM" (it needs more than `room` bytes), or words.
///
/// # Safety
/// The strings are NUL-terminated, `report` (its `size` set) and `why` (`why_size` bytes) are null or writable, and
/// `progress` is null or callable with `context` during the call.
#[no_mangle]
pub unsafe extern "C" fn nebula_switch_convert(
    path: *const c_char,
    folder: *const c_char,
    with_movies: i32,
    room: u64,
    progress: Option<NebulaSwitchProgress>,
    context: *mut c_void,
    report: *mut NebulaSwitchReport,
    why: *mut c_char,
    why_size: u32,
) -> i32 {
    say("", why, why_size);
    let (Some(path), Some(folder)) = (path_of(path), path_of(folder)) else {
        say("no folder was given", why, why_size);
        return 0;
    };
    let mut made = NebulaSwitchReport { size: size_of::<NebulaSwitchReport>() as u32, ..Default::default() };
    let mut tell = |done: u64, total: u64| progress.is_none_or(|f| f(context, done, total) != 0);
    let end = catch_unwind(AssertUnwindSafe(|| convert(&path, &folder, Movies::from_word(with_movies), room, &mut made, &mut tell)));
    if !report.is_null() && (*report).size == made.size {
        *report = made;
    }
    match end {
        Ok(Ok(())) => 1,
        Ok(Err(error)) => {
            say(&format!("{error:#}"), why, why_size);
            0
        }
        Err(_) => {
            say("the converter stopped", why, why_size);
            0
        }
    }
}

#[cfg(test)]
mod tests {
    use super::*;
    use crate::cook::movie_cook::tests::{vp9_webm, VP9};

    /// A dump with no pictures and two cutscenes, one a VP9 WebM and one that is not.
    fn dump(root: &Path) -> PathBuf {
        let data = root.join("romfs").join("data");
        let textures = data.join("texture_replace");
        let movies = data.join("video_replace/MarioGalaxy/MovieData");
        fs::create_dir_all(&textures).unwrap();
        fs::create_dir_all(data.join("ondemand_texture_replace/MarioGalaxy")).unwrap();
        fs::create_dir_all(&movies).unwrap();
        fs::write(textures.join("MarioGalaxy.hix"), [b"HIDX".as_slice(), &0u32.to_le_bytes()].concat()).unwrap();
        fs::write(textures.join("MarioGalaxy.har"), [b"HARC".as_slice(), &[0; 8]].concat()).unwrap();
        let frames: Vec<Vec<u8>> = VP9.iter().map(|f| f.to_vec()).collect();
        fs::write(movies.join("PrologueA.webm"), vp9_webm(16, 16, 16_666_667, &frames)).unwrap();
        fs::write(movies.join("PrologueB.webm"), b"video").unwrap();
        root.to_path_buf()
    }

    fn names(folder: &Path) -> Vec<String> {
        let mut names: Vec<String> = fs::read_dir(folder).unwrap().map(|e| e.unwrap().file_name().into_string().unwrap()).collect();
        names.sort();
        names
    }

    #[test]
    fn cutscenes_are_copied_or_cooked_as_asked() {
        let root = tempfile::tempdir().unwrap();
        let source = dump(&root.path().join("dump"));
        // Cooked: the VP9 one as a .nmov of codec 2, the other left out.
        let cooked = root.path().join("cooked");
        let mut report = NebulaSwitchReport::default();
        convert(&source, &cooked, Movies::Cook, u64::MAX, &mut report, &mut |_, _| true).unwrap();
        assert_eq!(names(&cooked.join("movies")), ["PrologueA.nmov"]);
        let nmov = fs::read(cooked.join("movies/PrologueA.nmov")).unwrap();
        assert_eq!((&nmov[..4], nmov[0x24]), (b"NMOV".as_slice(), 2));
        assert_eq!((report.movies, report.movies_written, report.files, report.bytes), (2, 1, 1, nmov.len() as u64));
        // Copied: both as they are.
        let copied = root.path().join("copied");
        let mut report = NebulaSwitchReport::default();
        convert(&source, &copied, Movies::Copy, u64::MAX, &mut report, &mut |_, _| true).unwrap();
        assert_eq!(names(&copied.join("movies")), ["PrologueA.webm", "PrologueB.webm"]);
        assert_eq!((report.movies, report.movies_written), (2, 2));
        // None: no movies folder.
        let none = root.path().join("none");
        let mut report = NebulaSwitchReport::default();
        convert(&source, &none, Movies::None, u64::MAX, &mut report, &mut |_, _| true).unwrap();
        assert!(!none.join("movies").exists() && report.movies_written == 0);
        // A cook stopped on the way stops the whole conversion, and leaves no half movie.
        let stopped = root.path().join("stopped");
        let mut report = NebulaSwitchReport::default();
        let error = convert(&source, &stopped, Movies::Cook, u64::MAX, &mut report, &mut |done, _| done == 0).unwrap_err();
        assert_eq!(error.to_string(), "CANCELLED");
        assert!(names(&stopped.join("movies")).is_empty());
        assert_eq!((Movies::from_word(0), Movies::from_word(1), Movies::from_word(2)), (Movies::None, Movies::Copy, Movies::Cook));
    }
}
