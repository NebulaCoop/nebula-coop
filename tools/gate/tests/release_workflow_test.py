"""release_workflow_test.py: the version of a release, and its mod support (release.yml, cmake/nebula_options.cmake).

python -X utf8 -I tools/gate/tests/release_workflow_test.py

- The workflow's "Version and notes" step is run by bash on a planted folder (a CMakeLists.txt with the project's version, a
  .github/release-notes folder): v2.0.0-beta.1 is a pre-release (prefix Nebula-Beta, suffix -beta.1) that needs
  .github/release-notes/2.0.0-beta.1.md; v2.0.0 is a release (prefix Nebula, no suffix); a dry run names its version or
  takes CMakeLists.txt's; a tag that is not the project's version, or has another label, is refused.
- Every package job takes the version's label as NEBULA_VERSION_SUFFIX. NebulaCoop keeps mod support in every release, a
  beta too (co-op's built-in mods need it): no job turns NEBULA_MODS off, the LumaKit job always runs and every package is
  checked to hold the mod kit. A pre-release is created as a pre-release with its notes file.
- cmake/nebula_options.cmake, configured by cmake alone: NEBULA_MODS=OFF (as a variable or in the environment, the variable
  first) defines NEBULA_NO_MODS for every program, the version's label is -beta.<n> or nothing.
- Every package the game's update check asks for (runtime/src/update: Nebula-Setup.exe, the Linux tar.gz and AppImage, the Mac zip) gets its
  <package>.manifest in its job (the Windows job's "The update manifest" step is run by bash on a planted Setup), the job
  keeps it beside its package, and installer/sign-release.ps1 signs it.
- No package job adds to the release: its check job alone does (.github/actions/release-package), after tools/release_check.ps1
  passed the package, and the check jobs take every artifact the package jobs keep. Each way round that is planted and must
  be refused.
- No package waits for another: each check job waits only for its own package job, the signing of the Windows Setup only
  for its check, and each other package is signed when its check added it, one signing at a time. The action's "What there
  is to check" step is run by bash for each package and each result of its job: a package that was built is checked; one
  that was not fails, but the Mac app (it comes later, release-mac-later.yml). tools/release_upload.sh adds a file a
  published release does not have (a package that came later) and refuses one it has.
- The Linux package holds the ray tracer: the rt-spirv job makes its shaders, the Linux build job waits, builds with -r and
  NEBULA_REQUIRE_RT, and build_linux.sh stops before it builds anything when the tracer's shaders are not there.
- The Linux package and the Android app are built on several machines at once and packed by the linux and android jobs:
  linux-build (-c x86-64-v3) and linux-baseline (-c x86-64-v2), android-native for each ABI (-JniOnly) and android
  (-JniFrom). The packing jobs wait for every half and take each one's artifact; each link taken away must be refused.
- The Mac app holds the tracer's shaders (release.yml and apple.yml): the rt-spirv job compiles them on Windows
  (.github/actions/rt-spirv), the Mac job waits for it, builds with -R on its artifact and has check_macos_app.py look for every
  one in the program. Each link of that is taken away in turn, which must be refused.
- The denoiser jobs build, test and keep the plug-in's three archives and add nothing to the release. The step that looks at the
  release's archives is run by bash on planted ones: the table's pass; one that is missing, or has other bytes, is refused. It looks on
  the repository the table's addresses name (upstream's), not this run's.
Exit 0 when every case holds.
"""
import os
import pathlib
import re
import shutil
import subprocess
import sys
import tempfile

HERE = pathlib.Path(__file__).resolve().parent
TREE = HERE.parents[2]
WORKFLOW = (TREE / ".github" / "workflows" / "release.yml").read_text(encoding="utf-8").replace("\r\n", "\n")
PACKAGE_ACTION = (TREE / ".github" / "actions" / "release-package" / "action.yml").read_text(encoding="utf-8").replace("\r\n", "\n")
SIGN_ACTION = (TREE / ".github" / "actions" / "sign-release" / "action.yml").read_text(encoding="utf-8").replace("\r\n", "\n")
failures = []


def check(ok, what):
    if not ok:
        failures.append(what)


def step_script(name, text=None):
    """The run: block of the step with this name (in release.yml, or in `text`)."""
    lines = (WORKFLOW if text is None else text).split("\n")
    at = next(i for i, line in enumerate(lines) if line.strip() == "- name: " + name)
    run = next(i for i in range(at, len(lines)) if lines[i].strip() == "run: |")
    indent = len(lines[run]) - len(lines[run].lstrip())
    body = []
    for line in lines[run + 1:]:
        if line.strip() and len(line) - len(line.lstrip()) <= indent:
            break
        body.append(line[indent + 2:] if line.strip() else "")
    return "\n".join(body)


def job_text(job):
    """A job's lines: from its name at two spaces to the next job."""
    match = re.search(r"^  %s:\n(.*?)(?=^  [a-z0-9-]+:\n|\Z)" % re.escape(job), WORKFLOW, flags=re.S | re.M)
    return match.group(1) if match else ""


def tracer_shader_faults(workflow, mac_job, action):
    """What keeps the Mac app of `workflow` from having the tracer's shaders."""
    def job(name):
        match = re.search(r"^  %s:\n(.*?)(?=^  [a-z0-9-]+:\n|\Z)" % re.escape(name), workflow, flags=re.S | re.M)
        return match.group(1) if match else ""

    makes, mac, bad = job("rt-spirv"), job(mac_job), []
    head = mac.split("runs-on")[0]
    if "runs-on: windows-latest" not in makes or "uses: ./.github/actions/rt-spirv" not in makes:
        bad.append("no rt-spirv job on Windows")
    if not re.search(r"needs: (?:rt-spirv|\[[^\]]*\brt-spirv\b[^\]]*\])", head) or (
            "if:" in head and "needs.rt-spirv.result == 'success'" not in head):
        bad.append("the Mac job does not wait for the shaders")
    if not re.search(r"translate_rt_shaders_msl\.py bound [^\n]*dxc\.exe\" \"\$out\"", action) or "bound.tsv" not in action or "*.spv" not in action:
        bad.append("the action does not compile the shaders")
    artifact = re.search(r"upload-artifact@.*?\n\s+name: (\S+)", action, re.S)
    if artifact is None or not re.search(r"download-artifact@[^\n]*\n\s+with:\n\s+name: %s\n\s+path: \$\{\{ runner\.temp \}\}/rt-spirv\n"
                                         % re.escape(artifact.group(1)), mac):
        bad.append("the Mac job does not take the shaders' artifact")
    if not re.search(r"sh platform/apple/build_macos\.sh [^\n]*-R \"\$RUNNER_TEMP/rt-spirv\"", mac):
        bad.append("the Mac app is built without -R")
    if not re.search(r"check_macos_app\.py [^\n]*--rt-msl \"\$RUNNER_TEMP/rt-spirv\"", mac):
        bad.append("nothing looks for the shaders in the app")
    if not all(re.search(r"^  DXC_%s: \S+$" % name, workflow, re.M) for name in ("RELEASE", "ARCHIVE", "SHA256")):
        bad.append("the DirectX Shader Compiler is not pinned")
    return bad


def bash():
    for candidate in (r"C:\Program Files\Git\bin\bash.exe", r"C:\Program Files\Git\usr\bin\bash.exe", "/bin/bash", "/usr/bin/bash"):
        if pathlib.Path(candidate).is_file():
            return candidate
    return shutil.which("bash")


def version_step(tmp, tag="", dry_version="", notes=(), project="2.0.0"):
    """Runs the step in a planted folder; (exit code, {output: value}, the output text)."""
    work = pathlib.Path(tempfile.mkdtemp(dir=tmp))
    (work / "CMakeLists.txt").write_text("cmake_minimum_required(VERSION 3.24)\nproject(Nebula VERSION %s LANGUAGES C CXX)\n" % project, encoding="utf-8")
    (work / ".github" / "release-notes").mkdir(parents=True)
    for version in notes:
        (work / ".github" / "release-notes" / (version + ".md")).write_text("Notes.\n", encoding="utf-8")
    out = work / "outputs.txt"
    script = "git() { echo 0123456789abcdef0123456789abcdef01234567; }\n" + step_script("Version and notes")
    env = dict(os.environ, GITHUB_OUTPUT=str(out), TAG=tag, INPUT_VERSION=dry_version)
    done = subprocess.run([bash(), "-c", script], cwd=work, env=env, capture_output=True, text=True)
    values = {}
    if out.is_file():
        for line in out.read_text(encoding="utf-8").splitlines():
            key, _, value = line.partition("=")
            values[key] = value
    return done.returncode, values, done.stdout + done.stderr


check(bash() is not None, "bash is found")
with tempfile.TemporaryDirectory(prefix="release-workflow-") as folder:
    tmp = pathlib.Path(folder)
    code, out, said = version_step(tmp, tag="v2.0.0-beta.1", notes=["2.0.0-beta.1"])
    check(code == 0 and out.get("version") == "2.0.0-beta.1" and out.get("prefix") == "Nebula-Beta" and out.get("suffix") == "-beta.1"
          and "mods" not in out, "v2.0.0-beta.1: a pre-release: %s %s" % (out, said))
    code, out, said = version_step(tmp, tag="v2.0.0-beta.1", notes=["2.0.0"])
    check(code != 0 and "release-notes/2.0.0-beta.1.md" in said, "v2.0.0-beta.1 without its notes is refused: %s" % said)
    code, out, said = version_step(tmp, tag="v2.0.0", notes=["2.0.0"])
    check(code == 0 and out.get("version") == "2.0.0" and out.get("prefix") == "Nebula" and out.get("suffix") == ""
          , "v2.0.0: a release: %s %s" % (out, said))
    code, out, said = version_step(tmp, tag="v2.0.0", notes=[])
    check(code != 0 and "release-notes/2.0.0.md" in said, "v2.0.0 without its notes is refused: %s" % said)
    code, out, said = version_step(tmp, tag="v2.1.0", notes=["2.1.0"])
    check(code != 0 and "not the version in CMakeLists.txt" in said, "a tag that is not the project's version is refused: %s" % said)
    code, out, said = version_step(tmp, tag="v2.0.0-rc.1", notes=["2.0.0-rc.1"])
    check(code != 0, "a label other than -beta.<n> is refused: %s" % said)
    code, out, said = version_step(tmp, tag="")
    check(code == 0 and out.get("version") == "2.0.0" and out.get("suffix") == "",
          "a dry run with no version builds the project's version: %s %s" % (out, said))
    code, out, said = version_step(tmp, dry_version="2.0.0-beta.1", notes=["2.0.0-beta.1"])
    check(code == 0 and out.get("version") == "2.0.0-beta.1" and out.get("suffix") == "-beta.1"
          and out.get("prefix") == "Nebula-Beta", "a dry run that names the beta builds it as the beta: %s %s" % (out, said))
    code, out, said = version_step(tmp, dry_version="v2.0.0-beta.1", notes=["2.0.0-beta.1"])
    check(code == 0 and out.get("version") == "2.0.0-beta.1", "a dry run's version may carry the v: %s" % said)
    code, out, said = version_step(tmp, dry_version="2.0.0-beta.1", notes=[])
    check(code != 0 and "release-notes/2.0.0-beta.1.md" in said, "a dry run that names the beta needs its notes too: %s" % said)
    code, out, said = version_step(tmp, dry_version="2.0.0-beta.2", notes=["2.0.0-beta.2"], project="2.0.1")
    check(code != 0, "a dry run's version of another project version is refused: %s" % said)

    # ---- the jobs
    for job in ("windows-hosts", "windows-game", "windows-setup", "linux", "macos", "android"):
        text = job_text(job)
        check("NEBULA_VERSION_SUFFIX: ${{ needs.release.outputs.suffix }}" in text,
              "the %s job takes the version's label from the release job" % job)
    check("NEBULA_MODS:" not in WORKFLOW and "-NoMods" not in WORKFLOW and "--no-mods" not in WORKFLOW,
          "no job turns mod support off")
    check("if:" not in job_text("lumakit").split("runs-on")[0], "the lumakit job always runs")
    for job in ("windows-setup", "linux", "macos", "android"):
        text = job_text(job)
        head = text.split("runs-on")[0]
        check("lumakit" in head and "check_mod_support_package.py" in text and "--mods" in text,
              "the %s job waits for the LumaKit check and checks its package holds the mod kit" % job)
    draft = step_script("The draft release")
    check("*-*) prerelease=--prerelease" in draft and '--notes-file ".github/release-notes/$VERSION.md"' in draft,
          "a version with a label is created as a pre-release, with its notes file")
    check("workflow_dispatch" in WORKFLOW and "      version:\n        description: A dry run's version" in WORKFLOW,
          "a dry run can be told its version")

    # ---- the Mac job takes the compiler check.yml pins; the Linux start check runs the validation layer; the notes hold measured
    # numbers, not placeholders
    macos = job_text("macos")
    check("brew install llvm" not in macos and "LLVM-$LLVM_VERSION-macOS-ARM64.tar.xz" in macos,
          "the Mac job takes the pinned compiler of check.yml, not Homebrew's newest")
    check("runs-on: macos-15-intel" in job_text("macos-intel"), "the Intel Mac's start check runs on an Intel Mac")
    # The tracer's shaders in the Mac app, and each link of the way there taken away.
    action = (TREE / ".github" / "actions" / "rt-spirv" / "action.yml").read_text(encoding="utf-8").replace("\r\n", "\n")
    apple = (TREE / ".github" / "workflows" / "apple.yml").read_text(encoding="utf-8").replace("\r\n", "\n")
    for name, workflow, job in (("release.yml", WORKFLOW, "macos"), ("apple.yml", apple, "apple")):
        check(not tracer_shader_faults(workflow, job, action), "%s: %s" % (name, tracer_shader_faults(workflow, job, action)))
        for what, taken, given in (
                ("the job's Windows runner", "runs-on: windows-latest", "runs-on: macos-15"),
                ("the wait for the shaders", ", rt-spirv]" if name == "release.yml" else "needs: rt-spirv\n", "]" if name == "release.yml" else "\n"),
                ("the artifact", "name: rt-spirv-metal", "name: rt-spirv"),
                ("-R", ' -R "$RUNNER_TEMP/rt-spirv"', ""),
                ("the look for them in the app", ' --rt-msl "$RUNNER_TEMP/rt-spirv"', ""),
                ("the compiler's pin", "  DXC_SHA256: ", "  DXC_SUM: ")):
            planted = workflow.replace(taken, given)
            check(planted != workflow and tracer_shader_faults(planted, job, action), "planted: %s without %s is refused" % (name, what))
    planted = WORKFLOW.replace("needs.rt-spirv.result == 'success' && ", "")
    check(planted != WORKFLOW and tracer_shader_faults(planted, "macos", action), "planted: a Mac job that goes on after a failed rt-spirv job is refused")
    planted = action.replace("translate_rt_shaders_msl.py bound", "translate_rt_shaders_msl.py selftest")
    check(planted != action and tracer_shader_faults(WORKFLOW, "macos", planted), "planted: an action that compiles nothing is refused")
    linux = job_text("linux")
    check("--gpu-validation 1" in linux and "vulkan-validationlayers" in linux and "VK-LIVE-ERR" in linux,
          "the Linux start check runs the validation layer and fails on its errors")
    check("GLIBC_" in linux and "GITHUB_STEP_SUMMARY" in linux, "the Linux job prints the glibc and libstdc++ the program needs")
    notes = (TREE / ".github" / "release-notes" / "2.0.0-beta.1.md").read_text(encoding="utf-8")
    check("_LINUX" not in notes, "the beta's notes hold the measured glibc and libstdc++, not a placeholder")

    # ---- cmake/nebula_options.cmake
    # Visual Studio's cmake first (the build's own): another on the PATH may be an MSYS one, which reads Windows paths its own way.
    candidates = [str(p) for p in pathlib.Path("C:/Program Files").glob(
        "Microsoft Visual Studio/*/*/Common7/IDE/CommonExtensions/Microsoft/CMake/CMake/bin/cmake.exe")] + [
        "C:/Program Files/CMake/bin/cmake.exe", shutil.which("cmake")]
    cmake = next((c for c in candidates if c and pathlib.Path(c).is_file()), None)
    check(cmake is not None, "cmake is found")
    if cmake:
        project = tmp / "options"
        project.mkdir()
        (project / "CMakeLists.txt").write_text(
            'cmake_minimum_required(VERSION 3.24)\nproject(options NONE)\n'
            'include("%s/cmake/nebula_options.cmake")\n'
            'get_directory_property(defs COMPILE_DEFINITIONS)\n'
            'message(STATUS "RESULT defs=[${defs}] suffix=[${NEBULA_VERSION_SUFFIX}] mods=[${NEBULA_MODS}]")\n' % TREE.as_posix(), encoding="utf-8")

        def configure(*args, **env):
            build = pathlib.Path(tempfile.mkdtemp(dir=tmp))
            full = {k: v for k, v in os.environ.items() if k not in ("NEBULA_MODS", "NEBULA_VERSION_SUFFIX")}
            full.update(env)
            done = subprocess.run([cmake, "-S", str(project), "-B", str(build), *args], env=full, capture_output=True, text=True)
            match = re.search(r"RESULT defs=\[(.*?)\] suffix=\[(.*?)\] mods=\[(.*?)\]", done.stdout)
            return done.returncode, (match.groups() if match else None), done.stdout + done.stderr

        code, got, said = configure()
        check(code == 0 and got == ("", "", "ON"), "by default: mods, no label, NEBULA_NO_MODS not defined: %s" % (got,))
        code, got, said = configure("-DNEBULA_MODS=OFF")
        check(code == 0 and got and "NEBULA_NO_MODS=1" in got[0] and got[2] == "OFF", "-DNEBULA_MODS=OFF defines NEBULA_NO_MODS: %s" % (got,))
        code, got, said = configure(NEBULA_MODS="OFF")
        check(code == 0 and got and "NEBULA_NO_MODS=1" in got[0], "the environment's NEBULA_MODS=OFF does too: %s" % (got,))
        code, got, said = configure("-DNEBULA_MODS=ON", NEBULA_MODS="OFF")
        check(code == 0 and got and got[0] == "" and got[2] == "ON", "the variable comes before the environment: %s" % (got,))
        code, got, said = configure(NEBULA_VERSION_SUFFIX="-beta.1")
        check(code == 0 and got and got[1] == "-beta.1", "the environment's version label is taken: %s" % (got,))
        code, got, said = configure("-DNEBULA_VERSION_SUFFIX=-beta.12")
        check(code == 0 and got and got[1] == "-beta.12", "so is the variable's: %s" % (got,))
        code, got, said = configure("-DNEBULA_VERSION_SUFFIX=-rc.1")
        check(code != 0 and "-beta.<n>" in said, "a label that is not -beta.<n> stops the configure: %s" % said[-200:])

    # ---- platform/sdl/CMakeLists.txt: the tracer's block, run by cmake as a script (its target commands stood in for).
    if cmake:
        sdl = (TREE / "platform" / "sdl" / "CMakeLists.txt").read_text(encoding="utf-8").replace("\r\n", "\n")
        block = re.search(r"(?m)^    if\(GALAXY_RT_SHADER_DIR_SPIRV\)\n.*?^    endif\(\)\n", sdl, re.S)
        check(block is not None, "platform/sdl/CMakeLists.txt has the tracer's block")
        script = tmp / "tracer_block.cmake"
        script.write_text('function(target_include_directories)\nendfunction()\nfunction(target_compile_definitions)\n'
                          '  message(STATUS "DEFINED ${ARGN}")\nendfunction()\n' + (block.group(0) if block else "") +
                          'message(STATUS "WENT ON")\n', encoding="utf-8", newline="\n")

        def tracer_block(folder=None, require=None):
            env = {k: v for k, v in os.environ.items() if k != "NEBULA_REQUIRE_RT"}
            if require is not None:
                env["NEBULA_REQUIRE_RT"] = require
            more = ["-DGALAXY_RT_SHADER_DIR_SPIRV=%s" % folder.as_posix()] if folder else []
            done = subprocess.run([cmake, *more, "-P", str(script)], env=env, capture_output=True, text=True)
            return done.returncode, done.stdout + done.stderr

        code, said = tracer_block(require="ON")
        check(code != 0 and "package with ray tracing" in said and "WENT ON" not in said,
              "planted: a package configure with no tracer shaders stops: %d %r" % (code, said[-300:]))
        code, said = tracer_block()
        check(code == 0 and "ray tracing will not" in said and "WENT ON" in said, "a developer's configure without them warns and goes on: %r" % said[-300:])
        headers = tmp / "headers"
        headers.mkdir()
        (headers / "rt_shaders_spirv.h").write_text("// stand-in\n", encoding="utf-8")
        code, said = tracer_block(folder=headers, require="ON")
        check(code == 0 and "GALAXY_RT_SPIRV=1" in said, "with the shaders' folder the tracer is built in: %d %r" % (code, said[-300:]))

# The update manifests: the game on Windows takes a Setup only with Nebula-Setup.exe.manifest and its signature.
with tempfile.TemporaryDirectory(prefix="release-manifest-") as folder:
    dist = pathlib.Path(folder) / "dist"
    dist.mkdir()
    (dist / "Nebula-Setup.exe").write_bytes(b"MZ setup")
    python = pathlib.Path(sys.executable).as_posix()
    script = 'python() { "%s" "$@"; }\n' % python + step_script("The update manifest")
    env = dict(os.environ, RUNNER_TEMP=pathlib.Path(folder).as_posix(), VERSION="2.0.0")
    done = subprocess.run([bash(), "-c", script], cwd=TREE, env=env, capture_output=True, text=True)
    manifest = dist / "Nebula-Setup.exe.manifest"
    text = manifest.read_text(encoding="ascii") if manifest.is_file() else ""
    check(done.returncode == 0 and "version=2.0.0\nasset=Nebula-Setup.exe\nsize=8\n" in text,
          "the Windows job writes Nebula-Setup.exe.manifest: %d %r %s" % (done.returncode, text, done.stderr[-300:]))
windows = job_text("windows-setup")
check("dist/*Setup.exe.manifest" in windows.split("- name: Keep its manifest")[-1].split("- name:")[0],
      "the Windows job keeps the Setup's manifest")
for job, pattern in (("linux", "*.tar.gz"), ("macos", "macOS.zip")):
    check("tools/release_manifest.py" in job_text(job), "the %s job writes its package's manifest" % job)
linux_job = job_text("linux")
check(re.search(r'"\$RUNNER_TEMP"/dist-appimage/\*\.AppImage; do\n +python3 tools/release_manifest\.py', linux_job) is not None,
      "the Linux job writes the AppImage's manifest")
check("${{ runner.temp }}/dist-appimage/*" in linux_job.split("- name: Keep it")[-1], "the Linux job keeps the AppImage and its manifest")
signing = (TREE / "installer" / "sign-release.ps1").read_text(encoding="utf-8")
listed = re.search(r"\$manifests = @\(([^)]*)\)", signing)
names = re.findall(r'"\$prefix-([^"]+)\.manifest"', listed.group(1)) if listed else []
appimage = re.search(r'\$appImage = "\$prefix-([^"]+)"', signing)
names += [appimage.group(1)] if appimage and '"$appImage.manifest"' in (listed.group(1) if listed else "") else []
check(sorted(names) == ["Linux-x64.tar.gz", "Linux-x86_64.AppImage", "Setup.exe", "macOS.zip"],
      "sign-release.ps1 signs the four manifests: %s" % names)
linux_asset = (TREE / "runtime" / "src" / "update" / "update_install_linux.cpp").read_text(encoding="utf-8")
check('"Nebula-Linux-"' in linux_asset and '".AppImage"' in linux_asset, "the Linux update check asks for Nebula-Linux-<arch>.AppImage")
windows_asset = (TREE / "runtime" / "src" / "update" / "update_install_windows.cpp").read_text(encoding="utf-8")
check('"Nebula-Setup.exe"' in windows_asset and '"Nebula-Beta-Setup.exe"' in windows_asset,
      "the Windows update check asks for Nebula-Setup.exe (and the beta's)")

# D-09: files reach a release only through tools/release_upload.sh, which adds them to a draft and refuses a published
# release; the draft step uses a draft again and refuses a published one. Both run by bash with a stand-in gh that
# answers isDraft as planted and logs what it was asked.
check("gh release upload" not in WORKFLOW.replace(step_script("The draft release"), ""), "no job uploads but through release_upload.sh")

PACKAGE_JOBS = ("windows-setup", "linux", "macos", "android")
# Each package's check job: (the package, its artifacts' first name; the job that builds it).
CHECK_JOBS = {"check-windows": ("windows-setup", "windows-setup"), "check-linux": ("linux-x64", "linux"),
              "check-mac": ("macos-universal", "macos"), "check-android": ("android", "android")}
USES_PACKAGE = "uses: ./.workflow/.github/actions/release-package\n"


def release_faults(workflow, action=PACKAGE_ACTION):
    """What lets `workflow` (with its release-package `action`) hand out a package tools/release_check.ps1 did not pass."""
    def job(name):
        match = re.search(r"^  %s:\n(.*?)(?=^  [a-z0-9-]+:\n|\Z)" % re.escape(name), workflow, flags=re.S | re.M)
        return match.group(1) if match else ""

    names = re.findall(r"(?m)^  ([a-z0-9-]+):$", workflow.partition("\njobs:\n")[2])
    bad = ["the %s job adds to the release itself" % n for n in names
           if re.search(r"(?m)^ *[^#\n]*(?:bash|sh) +tools/release_upload\.sh", job(n))]
    bad += ["the %s job uses the release-package action, not being a check job" % n for n in names
            if n not in CHECK_JOBS and USES_PACKAGE in job(n)]
    for check_name, (package, package_job) in CHECK_JOBS.items():
        text = job(check_name)
        head = text.partition("\n    steps:\n")[0]
        needs = re.search(r"needs: \[([^\]]*)\]", head)
        if not text:
            bad.append("no %s job" % check_name)
            continue
        if not needs or {n.strip() for n in needs.group(1).split(",")} != {"release", package_job}:
            bad.append("the %s job does not wait for the %s job alone" % (check_name, package_job))
        if "runs-on: windows-" not in head:
            bad.append("the %s job is not on Windows" % check_name)
        if "continue-on-error" in text:
            bad.append("the %s job goes on past a failure" % check_name)
        given = text.partition(USES_PACKAGE)[2]
        if (USES_PACKAGE not in text or "package: %s\n" % package not in given
                or "built: ${{ needs.%s.result }}\n" % package_job not in given or "path: .workflow\n" not in text):
            bad.append("the %s job does not check the %s package as its job built it" % (check_name, package))
        for artifact in re.findall(r"upload-artifact@[^\n]*\n\s+with:\n\s+name: (\S+)", job(package_job)):
            if not artifact.startswith(package):
                bad.append("the %s artifact of the %s job is not checked" % (artifact, package_job))
    all_steps = re.split(r"(?m)^    - ", action.partition("\n  steps:\n")[2])[1:]
    if "continue-on-error" in action:
        bad.append("the release-package action goes on past a failure")
    built = [i for i, s in enumerate(all_steps) if s.startswith("name: What there is to check\n") and "id: built\n" in s]
    download = [i for i, s in enumerate(all_steps) if "actions/download-artifact@" in s and "pattern: ${{ inputs.package }}*" in s
                and "merge-multiple: true" in s and "path: ${{ runner.temp }}/dist\n" in s]
    checked = [i for i, s in enumerate(all_steps) if re.search(
        r"\.\\tools\\release_check\.ps1 -Path \(Join-Path \$env:RUNNER_TEMP 'dist'\) -SkipDefender -NoPrivateTerms\n\s+exit \$LASTEXITCODE\n", s)
        and re.findall(r"(?m)^\s+if: (.*)$", s) == ["steps.built.outputs.check == 'true'"] and "shell: powershell" in s]
    uploads = [i for i, s in enumerate(all_steps) if "tools/release_upload.sh" in s]
    if built != [0]:
        bad.append("the action does not first say whether its package was built")
    if len(download) != 1:
        bad.append("the action does not take the package's artifact")
    if len(checked) != 1:
        bad.append("the action does not run the release check on it, failing with it")
    if len(uploads) != 1 or not checked or not uploads[0] > checked[0]:
        bad.append("the package is not added to the release after its check")
    elif re.findall(r"(?m)^\s+if: (.*)$", all_steps[uploads[0]]) != ["inputs.publish == 'true' && steps.built.outputs.check == 'true'"]:
        bad.append("the upload does not wait for the check's success")
    return bad


check(not release_faults(WORKFLOW), "release.yml: %s" % release_faults(WORKFLOW))
for what, taken, given in (
        ("a package job that uploads itself", "      - name: Keep it\n",
         "      - name: Add it now\n        run: bash tools/release_upload.sh \"$TAG\" dist/*\n      - name: Keep it\n"),
        ("a check job that does not wait for the Linux package", "    name: Release check (linux-x64)\n    needs: [release, linux]\n",
         "    name: Release check (linux-x64)\n    needs: [release]\n"),
        ("a check job that waits for another package", "    name: Release check (windows-setup)\n    needs: [release, windows-setup]\n",
         "    name: Release check (windows-setup)\n    needs: [release, windows-setup, android]\n"),
        ("a package the checks do not take", "          package: linux-x64\n", "          package: linux\n"),
        ("a check of another job's result", "          built: ${{ needs.android.result }}\n", "          built: success\n"),
        ("a check job that goes on past a failure", "    name: Release check (android)\n",
         "    name: Release check (android)\n    continue-on-error: true\n")):
    planted = WORKFLOW.replace(taken, given, 1)
    check(planted != WORKFLOW and release_faults(planted), "planted: %s is refused" % what)
for what, taken, given in (
        ("no run of the release check", ".\\tools\\release_check.ps1 -Path", "Write-Output"),
        ("a check whose failure is dropped", "        exit $LASTEXITCODE\n    - name: Add it to the release",
         "        exit 0\n    - name: Add it to the release"),
        ("a check that may be skipped", "    - name: Release check\n", "    - name: Release check\n      if: false\n"),
        ("a check that is skipped when the package was built", "    - name: Release check\n      if: steps.built.outputs.check == 'true'\n",
         "    - name: Release check\n      if: steps.built.outputs.check == 'false'\n"),
        ("an action that does not say what was built", "    - name: What there is to check\n", "    - name: Something\n"),
        ("an upload that goes on after a failed check", "    - name: Add it to the release\n      if: inputs",
         "    - name: Add it to the release\n      if: always() && inputs")):
    planted = PACKAGE_ACTION.replace(taken, given, 1)
    check(planted != PACKAGE_ACTION and release_faults(WORKFLOW, planted), "planted: %s is refused" % what)


# The Linux package's ray tracer, and each link of the way there taken away.
def linux_tracer_faults(workflow):
    def job(name):
        match = re.search(r"^  %s:\n(.*?)(?=^  [a-z0-9-]+:\n|\Z)" % re.escape(name), workflow, flags=re.S | re.M)
        return match.group(1) if match else ""

    # The Linux package's program is built by the linux-build job (the x86-64-v2 game module beside it by linux-baseline).
    makes, linux, bad = job("rt-spirv"), job("linux-build"), []
    head = linux.partition("\n    steps:\n")[0]
    if not re.search(r'compile_rt_shaders\.py spirv "\$RUNNER_TEMP/dxc/bin/x64/dxc\.exe" "\$RUNNER_TEMP/rt-header/rt_shaders_spirv\.h"', makes):
        bad.append("nothing makes the tracer's shaders for Linux")
    if "name: rt-spirv-linux\n" not in makes:
        bad.append("they are not kept")
    if not re.search(r"needs: \[[^\]]*\brt-spirv\b[^\]]*\]", head) or "needs.rt-spirv.result == 'success'" not in head:
        bad.append("the Linux job does not wait for them")
    if not re.search(r"download-artifact@[^\n]*\n\s+with:\n\s+name: rt-spirv-linux\n\s+path: \$\{\{ runner\.temp \}\}/rt-header\n", linux):
        bad.append("the Linux job does not take them")
    if "NEBULA_REQUIRE_RT: 'ON'" not in head:
        bad.append("a Linux build without the tracer does not stop")
    if not re.search(r'sh platform/linux/build_linux\.sh [^\n]*-r "\$RUNNER_TEMP/rt-header"', linux):
        bad.append("the Linux build is made without -r")
    return bad


check(not linux_tracer_faults(WORKFLOW), "release.yml: %s" % linux_tracer_faults(WORKFLOW))


# The Linux package and the Android app, built in halves at once and packed once every half is there.
def split_build_faults(workflow):
    def job(name):
        match = re.search(r"^  %s:\n(.*?)(?=^  [a-z0-9-]+:\n|\Z)" % re.escape(name), workflow, flags=re.S | re.M)
        return match.group(1) if match else ""

    def head(name):
        return job(name).partition("\n    steps:\n")[0]

    bad = []
    if not re.search(r'sh platform/linux/build_linux\.sh [^\n]*-c x86-64-v3\n', job("linux-build")):
        bad.append("the Linux build job does not leave the x86-64-v2 module to another machine")
    if not re.search(r'sh platform/linux/build_linux\.sh [^\n]*-c x86-64-v2\n', job("linux-baseline")):
        bad.append("no job builds the x86-64-v2 module")
    if "if: needs.release.outputs.only != 'mac'" not in head("linux-baseline"):
        bad.append("a run for the Mac app alone builds the Linux x86-64-v2 module")
    for needed, artifact in (("linux-build", "linux-bin"), ("linux-baseline", "linux-game-x86-64-v2")):
        if "name: %s\n" % artifact not in job(needed):
            bad.append("the %s job keeps no %s" % (needed, artifact))
        if not re.search(r"needs: \[[^\]]*\b%s\b[^\]]*\]" % needed, head("linux")) or "needs.%s.result == 'success'" % needed not in head("linux"):
            bad.append("the Linux package does not wait for the %s job" % needed)
        if not re.search(r"download-artifact@[^\n]*\n\s+with:\n\s+name: %s\n" % artifact, job("linux")):
            bad.append("the Linux package does not take %s" % artifact)
    native = job("android-native")
    if "abi: [arm64-v8a, x86_64]" not in native or not re.search(r"build_apk\.ps1 [^\n]*`\n[^\n]*-Abis \$env:ABI -JniOnly\n", native):
        bad.append("the Android libraries are not built for each ABI by its own job")
    if "name: android-jni-${{ matrix.abi }}\n" not in native:
        bad.append("the Android library jobs keep nothing")
    if not re.search(r"needs: \[[^\]]*\bandroid-native\b[^\]]*\]", head("android")) or "needs.android-native.result == 'success'" not in head("android"):
        bad.append("the Android app does not wait for its libraries")
    if "pattern: android-jni-*\n" not in job("android") or "-JniFrom (Join-Path $temp 'jni')" not in job("android"):
        bad.append("the Android app is not made from its libraries")
    return bad


check(not split_build_faults(WORKFLOW), "release.yml: %s" % split_build_faults(WORKFLOW))
for what, taken, given in (
        ("the Linux build's -c", " -r \"$RUNNER_TEMP/rt-header\" -c x86-64-v3", " -r \"$RUNNER_TEMP/rt-header\""),
        ("the wait for the x86-64-v2 module", "needs: [release, lumakit, linux-build, linux-baseline]", "needs: [release, lumakit, linux-build]"),
        ("the x86-64-v2 module's artifact", "name: linux-game-x86-64-v2\n          path: ${{ runner.temp }}/x86-64-v2", "name: other\n          path: x"),
        ("an ABI's job", "abi: [arm64-v8a, x86_64]", "abi: [arm64-v8a]"),
        ("the wait for the libraries", "needs: [release, lumakit, android-native]", "needs: [release, lumakit]"),
        ("-JniFrom", " -JniFrom (Join-Path $temp 'jni')", "")):
    planted = WORKFLOW.replace(taken, given)
    check(planted != WORKFLOW and split_build_faults(planted), "planted: %s taken away is refused" % what)
for what, taken, given in (
        ("the shaders' compile", "compile_rt_shaders.py spirv", "compile_rt_shaders.py query"),
        ("the wait for them", "needs: [release, ffx-shaders, rt-spirv]", "needs: [release, ffx-shaders]"),
        ("their artifact", "name: rt-spirv-linux\n          path: ${{ runner.temp }}/rt-header\n", "name: other\n          path: x\n"),
        ("the requirement", "NEBULA_REQUIRE_RT: 'ON'", "NEBULA_REQUIRE_RT: 'OFF'"),
        ("-r", ' -r "$RUNNER_TEMP/rt-header"', "")):
    planted = WORKFLOW.replace(taken, given)
    check(planted != WORKFLOW and linux_tracer_faults(planted), "planted: a Linux package without %s is refused" % what)


def linux_build(require, **more):
    """platform/linux/build_linux.sh with stand-in deps and LLVM, no -r and no dxc: (exit code, output)."""
    with tempfile.TemporaryDirectory(prefix="release-linux-") as folder:
        folder = pathlib.Path(folder)
        (folder / "llvm" / "bin").mkdir(parents=True)
        (folder / "deps").mkdir()
        for tool in ("clang", "clang++", "ld.lld"):
            (folder / "llvm" / "bin" / tool).write_text("#!/bin/sh\nexit 1\n", encoding="utf-8", newline="\n")
            (folder / "llvm" / "bin" / tool).chmod(0o755)
        env = {k: v for k, v in os.environ.items() if k not in ("NEBULA_REQUIRE_RT", "NEBULA_REQUIRE_FSR3")}
        env["NEBULA_REQUIRE_RT"] = require
        # No dxc from here: the shell's own tools alone. The script's next step, the tree's platform checks, is stood in
        # for by a python3 that says it was reached.
        done = subprocess.run([bash(), "-c", 'export PATH=/usr/bin:/bin; python3() { echo "went on to build"; exit 7; }; '
                               '. "$0"', (TREE / "platform" / "linux" / "build_linux.sh").as_posix(),
                               "-d", (folder / "deps").as_posix(), "-l", (folder / "llvm").as_posix(), "-w", (folder / "work").as_posix()],
                              env=env, capture_output=True, text=True)
        return done.returncode, done.stdout + done.stderr


code, said = linux_build("ON")
check(code == 2 and "package with ray tracing" in said and "went on to build" not in said,
      "planted: a Linux package build with no tracer shaders stops before it builds: %d %r" % (code, said[-300:]))
code, said = linux_build("")
check(code == 7 and "this build holds no ray tracer" in said, "a developer's build without them goes on and says so: %d %r" % (code, said[-300:]))

FAKE_GH = r"""#!/bin/sh
echo "$*" >> '@LOG@'
case "$1 $2" in
'release view')
  case "$*" in
  *assets*) printf '%s\n' @ASSETS@ ;;
  *) case '@STATE@' in draft) echo true ;; published) echo false ;; *) exit 1 ;; esac ;;
  esac ;;
esac
exit 0
"""


def with_gh(script, state, assets=()):
    """Runs a script with a stand-in gh on PATH: state is 'draft', 'published' or 'none', assets the release's files.
    (exit code, gh's log, output)."""
    with tempfile.TemporaryDirectory() as folder:
        folder = pathlib.Path(folder)
        log = folder / "gh.log"
        text = FAKE_GH.replace("@LOG@", log.as_posix()).replace("@STATE@", state).replace("@ASSETS@", " ".join(assets) or "''")
        (folder / "gh").write_text(text, encoding="utf-8", newline="\n")
        (folder / "gh").chmod(0o755)
        # The stand-in first on PATH (bash takes a Windows PATH from its environment); a script that would reach the real gh
        # stops first, so no test talks to GitHub.
        env = dict(os.environ, GITHUB_REPOSITORY="owner/repo", GH_TOKEN="x", TAG="v2.0.0", VERSION="2.0.0",
                   PATH=str(folder) + os.pathsep + os.environ.get("PATH", ""))
        guard = 'case "$(command -v gh)" in */%s/gh) ;; *) echo "the stand-in gh is not the one found: $(command -v gh)"; exit 99 ;; esac; '
        done = subprocess.run([bash(), "-c", guard % folder.name + script],
                              cwd=TREE, env=env, capture_output=True, text=True)
        return done.returncode, log.read_text(encoding="utf-8") if log.is_file() else "", done.stdout + done.stderr


# The check job's upload step, on a planted folder as the artifacts unpack: every file of every folder, to a draft.
with tempfile.TemporaryDirectory(prefix="release-upload-") as folder:
    for name in ("dist/Nebula-Linux-x64.tar.gz", "dist-appimage/Nebula-Linux-x86_64.AppImage", "Nebula-Setup.exe"):
        path = pathlib.Path(folder) / "dist" / name
        path.parent.mkdir(parents=True, exist_ok=True)
        path.write_bytes(b"x")
    script = step_script("Add it to the release", PACKAGE_ACTION)


    code, asked, out = with_gh('command -v cygpath >/dev/null || cygpath() { echo "$2"; }; export RUNNER_TEMP="%s"\n' % pathlib.Path(folder).as_posix()
                               + script, "draft")
    sent = [line for line in asked.splitlines() if line.startswith("release upload")]
    check(code == 0 and len(sent) == 1 and all(n in sent[0] for n in ("Nebula-Linux-x64.tar.gz", "Nebula-Linux-x86_64.AppImage", "Nebula-Setup.exe")),
          "the check job adds every file of the artifact: %d %r %s" % (code, sent, out[-300:]))

# The release-package action's "What there is to check" step, for each package and each end of its job: (exit code, check=...).
def built_step(package, result):
    with tempfile.TemporaryDirectory(prefix="release-built-") as folder:
        out = pathlib.Path(folder) / "outputs.txt"
        env = dict(os.environ, GITHUB_OUTPUT=str(out), PACKAGE=package, BUILT=result)
        done = subprocess.run([bash(), "-e", "-c", step_script("What there is to check", PACKAGE_ACTION)], env=env, capture_output=True, text=True)
        said = out.read_text(encoding="utf-8") if out.is_file() else ""
        return done.returncode, said.strip(), done.stdout + done.stderr


for package in ("windows-setup", "linux-x64", "macos-universal", "android"):
    code, said, out = built_step(package, "success")
    check(code == 0 and said == "check=true", "a %s that was built is checked: %d %r %s" % (package, code, said, out))
for package in ("windows-setup", "linux-x64", "android"):
    for result in ("failure", "cancelled", "skipped"):
        code, said, out = built_step(package, result)
        check(code == 1 and said == "check=false", "planted: a %s that was not built (%s) fails its check: %d %r" % (package, result, code, said))
for result in ("cancelled", "failure", "skipped"):
    code, said, out = built_step("macos-universal", result)
    check(code == 0 and said == "check=false" and "::warning::" in out,
          "a Mac app that was not built (%s) comes later, with a warning: %d %r %s" % (result, code, said, out))
for name in CHECK_JOBS:
    head = job_text(name).partition("\n    steps:\n")[0]
    alone = "needs.release.outputs.only != 'mac'" in head
    check(alone == (name != "check-mac"), "a run for the Mac app alone runs check-mac and skips the other check jobs (%s)" % name)
    check("added: ${{ steps.package.outputs.added }}" in head, "the %s job says whether it added its package" % name)
# The signing: the Windows Setup's once it is on the release, without waiting for any other package; each other package's when
# its check added it, after the Windows signing; one at a time for a tag; the app signing key only in the Android app's.
SIGN_JOBS = {"sign": ("check-windows", "Sign the draft"), "sign-linux": ("check-linux", "Sign the draft (linux-x64)"),
             "sign-mac": ("check-mac", "Sign the draft (macos-universal)"), "sign-android": ("check-android", "Sign the draft (android)")}
for name, (check_job, title) in SIGN_JOBS.items():
    text = job_text(name)
    head = text.partition("\n    steps:\n")[0]
    needs = re.search(r"needs: \[([^\]]*)\]", head)
    needs = {n.strip() for n in needs.group(1).split(",")} if needs else set()
    check(needs == ({"release", check_job} | ({"sign"} if name != "sign" else set())),
          "the %s job waits for %s%s alone: %s" % (name, check_job, "" if name == "sign" else " and the Windows signing", sorted(needs)))
    check("name: %s\n" % title in head and "!cancelled()" in head and "needs.release.outputs.publish == 'true'" in head
          and "needs.%s.outputs.added == 'true'" % check_job in head, "the %s job signs when its package was added: %r" % (name, head))
    check("group: release-sign-${{ needs.release.outputs.tag }}\n      cancel-in-progress: false\n" in head,
          "the %s job signs one at a time for its tag" % name)
    check("uses: ./.workflow/.github/actions/sign-release\n" in text and "release-key: ${{ secrets.NEBULA_RELEASE_KEY }}" in text,
          "the %s job signs through the sign-release action" % name)
    check(("android: 'true'" in text) == (name == "sign-android"), "the app signing key signs only in the Android app's signing (%s)" % name)
later = step_script("Sign", SIGN_ACTION)
check("@('Setup.exe', 'Linux-x64.tar.gz', 'Linux-x86_64.AppImage', 'macOS.zip', 'Android.apk')" in later and "-Later $later" in later
      and "-SkipEvidence" in later, "the sign-release action lets every package come later")
check("inputs.android == 'true' && inputs.android-keystore || ''" in SIGN_ACTION, "the action takes the app signing key only when asked")
check(re.search(r"\[string\[\]\]\$Later = @\(\)", signing) and "$Later -contains ($name -replace '\\.manifest$', '')" in signing,
      "sign-release.ps1 signs without what -Later names, and its manifest")
# A run for the Mac app alone: never a dry run, needs the tag, and builds nothing else (the jobs the others need are skipped).
what = step_script("What this run builds")
for env, right in (({"MAC_ONLY": "true", "GITHUB_EVENT_NAME": "workflow_dispatch", "INPUT_TAG": "v2.0.0", "DRY_RUN": "false"}, True),
                   ({"MAC_ONLY": "true", "GITHUB_EVENT_NAME": "workflow_dispatch", "INPUT_TAG": "", "DRY_RUN": "false"}, False),
                   ({"MAC_ONLY": "true", "GITHUB_EVENT_NAME": "workflow_dispatch", "INPUT_TAG": "v2.0.0", "DRY_RUN": "true"}, False),
                   ({"MAC_ONLY": "", "GITHUB_EVENT_NAME": "workflow_dispatch", "INPUT_TAG": "v2.0.0", "DRY_RUN": "false"}, None)):
    with tempfile.TemporaryDirectory(prefix="release-what-") as folder:
        out = pathlib.Path(folder) / "outputs.txt"
        done = subprocess.run([bash(), "-e", "-c", what], env=dict(os.environ, GITHUB_OUTPUT=str(out), **env), capture_output=True, text=True)
        said = out.read_text(encoding="utf-8") if out.is_file() else ""
        if right is None:
            check(done.returncode == 0 and "only=" not in said and "publish=true" in said, "a release by hand builds everything: %r" % said)
        else:
            check((done.returncode == 0) == right and (("only=mac" in said and "publish=true" in said) if right else "only=" not in said),
                  "mac_only %r: %d %r" % (env, done.returncode, said))
for job in ("ffx-shaders", "windows-hosts", "windows-game", "denoiser-windows"):
    check("if: needs.release.outputs.only != 'mac'" in job_text(job).partition("\n    steps:\n")[0], "a run for the Mac app alone skips the %s job" % job)
check("if: needs.release.outputs.only != 'mac'" not in job_text("rt-spirv") + job_text("macos") + job_text("macos-intel"),
      "a run for the Mac app alone builds what the Mac app needs")

DENOISER_JOBS = ("denoiser-windows", "denoiser", "denoiser-check")


def denoiser_faults(workflow):
    """What keeps `workflow` from building the denoiser's archives, or lets it hand them out by itself."""
    def job(name):
        match = re.search(r"^  %s:\n(.*?)(?=^  [a-z0-9-]+:\n|\Z)" % re.escape(name), workflow, flags=re.S | re.M)
        return match.group(1) if match else ""

    jobs = {name: job(name) for name in DENOISER_JOBS}
    bad = ["no %s job" % name for name, text in jobs.items() if not text]
    for name, text in jobs.items():
        if re.search(r"release_upload\.sh|gh release (?:upload|create|edit)|gh api|continue-on-error", text):
            bad.append("the %s job hands something out, or goes on past a failure" % name)
    for name in DENOISER_JOBS[:2]:
        if "ctest --test-dir" not in jobs[name] or "pack.py zip" not in jobs[name]:
            bad.append("the %s job does not test the plug-in, or does not pack it" % name)
    if "system: linux64" not in jobs["denoiser"] or "system: macos" not in jobs["denoiser"]:
        bad.append("a system is missing")
    if "name: nebula-nrd-win64" not in jobs["denoiser-windows"] or "name: nebula-nrd-${{ matrix.system }}" not in jobs["denoiser"]:
        bad.append("an archive is not kept under its name")
    if "if: needs.release.outputs.publish == 'true'\n" not in jobs["denoiser-check"]:
        bad.append("the release's archives are not looked at in a release")
    if [n for n in PACKAGE_JOBS + tuple(CHECK_JOBS) if "denoiser" in job(n).split("runs-on")[0]]:
        bad.append("a package waits for the denoiser")
    return bad


check(not denoiser_faults(WORKFLOW), "release.yml's denoiser jobs: %s" % denoiser_faults(WORKFLOW))
for what, taken, given in (
        ("an archive added to the release", '          python3 -X utf8 -I tools/nrd_plugin/pack.py check "$RUNNER_TEMP/asked"\n',
         '          gh release upload "$TAG" "$RUNNER_TEMP"/built/*\n'),
        ("a plug-in that is not tested", '          ctest --test-dir "$RUNNER_TEMP/nrd" --output-on-failure\n', ""),
        ("no plug-in for the Mac", "          - system: macos\n", "          - system: other\n"),
        ("an archive under another name", "          name: nebula-nrd-win64\n", "          name: plugin\n"),
        ("a release whose archives nobody looks at", "      - name: The release's archives\n        if: needs", "      - name: The release's archives\n        if: false && needs")):
    planted = WORKFLOW.replace(taken, given, 1)
    check(planted != WORKFLOW and denoiser_faults(planted), "planted: %s is refused" % what)
sys.path.insert(0, str(TREE / "tools" / "nrd_plugin"))
import pack  # noqa: E402
with tempfile.TemporaryDirectory(prefix="release-denoiser-") as folder:
    folder = pathlib.Path(folder)
    heads = {"win64": b"MZ", "linux64": b"\x7fELF\x02", "macos": b"\xca\xfe\xba\xbe"}
    archives = {system: pack.zipped(system, {library: heads[system] + b"library", "NRD-LICENSE.txt": b"NVIDIA RTX SDKs LICENSE",
                                             "NOTICE-NVIDIA.txt": pack.SENTENCE}) for system, _, library in pack.SYSTEMS}
    for name, data in (("tools/nrd_plugin/pack.py", (TREE / "tools/nrd_plugin/pack.py").read_bytes()),
                       ("runtime/include/galaxy/nrd_packages.h", pack.table_text(archives, "v9.8.7").encode())):
        (folder / name).parent.mkdir(parents=True, exist_ok=True)
        (folder / name).write_bytes(data)
    step = step_script("The release's archives")
    # The stand-in gh takes a file of the planted release v9.8.7 of the repository the table's addresses name, not this run's
    # (NebulaCoop's table names upstream's release): gh release download TAG --repo R --pattern NAME --dir DIR.
    named = pack.ADDRESS.removeprefix("https://github.com/").removesuffix("/releases/download")
    head = ('python3() { "%s" "$@"; }\ngh() { [ "$1 $2 $3 $4 $5" = "release download v9.8.7 --repo %s" ] && mkdir -p "$9" && cp "release/$7" "$9/"; }\n'
            % (pathlib.Path(sys.executable).as_posix(), named))
    other = pack.zipped("macos", {"libnebula_nrd.dylib": heads["macos"] + b"another build", "NRD-LICENSE.txt": b"NVIDIA RTX SDKs LICENSE",
                                  "NOTICE-NVIDIA.txt": pack.SENTENCE})
    for what, release, right in (("the table's archives", archives, True), ("no archive for Linux", {**archives, "linux64": None}, False),
                                 ("another build's archive", {**archives, "macos": other}, False)):
        shutil.rmtree(folder / "release", ignore_errors=True)
        shutil.rmtree(folder / "temp", ignore_errors=True)
        (folder / "release").mkdir()
        (folder / "temp").mkdir()
        for system, data in release.items():
            if data is not None:
                (folder / "release" / pack.archive_name(system)).write_bytes(data)
        env = dict(os.environ, RUNNER_TEMP=(folder / "temp").as_posix(), GITHUB_REPOSITORY="owner/repo", GH_TOKEN="x")
        done = subprocess.run([bash(), "-e", "-o", "pipefail", "-c", head + step], cwd=folder, env=env, capture_output=True, text=True)
        said = done.stdout + done.stderr
        check((done.returncode == 0) == right and (right or "nebula-nrd-" in said), "%s on the release: %d %s" % (what, done.returncode, said[-300:]))

upload = 'sh tools/release_upload.sh "$TAG" dist/Nebula-Setup.exe'
code, asked, _ = with_gh(upload, "draft")
check(code == 0 and "release upload v2.0.0 dist/Nebula-Setup.exe --repo owner/repo --clobber" in asked and "delete-asset" not in asked,
      "release_upload.sh adds files to a draft: %d %r" % (code, asked))
code, asked, _ = with_gh(upload, "published", ("Nebula-Setup.exe", "Nebula-Setup.exe.sig", "SHA256SUMS"))
check(code == 1 and "release upload" not in asked and "delete-asset" not in asked,
      "planted: release_upload.sh refuses a file a published release has: %d %r" % (code, asked))
# The Mac app that came later: a published release takes the files it does not have, replaces nothing and takes nothing away.
code, asked, _ = with_gh('sh tools/release_upload.sh "$TAG" dist/Nebula-macOS.zip dist/Nebula-macOS.zip.manifest', "published",
                         ("Nebula-Setup.exe", "Nebula-Setup.exe.sig", "SHA256SUMS"))
check(code == 0 and "release upload v2.0.0 dist/Nebula-macOS.zip dist/Nebula-macOS.zip.manifest --repo owner/repo\n" in asked
      and "--clobber" not in asked and "delete-asset" not in asked,
      "release_upload.sh adds the Mac app to a published release that has none: %d %r" % (code, asked))
code, asked, _ = with_gh('sh tools/release_upload.sh "$TAG" dist/Nebula-macOS.zip dist/Nebula-macOS.zip.manifest', "published",
                         ("Nebula-Setup.exe", "Nebula-macOS.zip.manifest"))
check(code == 1 and "release upload" not in asked, "planted: one file a published release has refuses them all: %d %r" % (code, asked))
code, asked, _ = with_gh(upload, "none")
check(code == 1 and "release upload" not in asked, "planted: release_upload.sh refuses a release that is not there: %d %r" % (code, asked))
# A draft signed before: what was signed over the files put there again goes first, the rest stays.
signed = ("Nebula-Setup.exe", "Nebula-Setup.exe.sig", "Nebula-Setup.exe.manifest", "Nebula-Setup.exe.manifest.sig", "Nebula-Android.apk",
          "Nebula-Android.apk.sig", "Nebula-macOS.zip.manifest.sig", "SHA256SUMS")
code, asked, out = with_gh('sh tools/release_upload.sh "$TAG" dist/Nebula-Setup.exe dist/Nebula-Setup.exe.manifest', "draft", signed)
gone = sorted(line.split()[3] for line in asked.splitlines() if line.startswith("release delete-asset"))
check(code == 0 and gone == ["Nebula-Setup.exe.manifest.sig", "Nebula-Setup.exe.sig", "SHA256SUMS"] and asked.rstrip().endswith("--clobber"),
      "planted: a Setup put in a signed draft again takes its stale signatures away first: %d %s %r" % (code, gone, out[-300:]))
code, asked, out = with_gh('sh tools/release_upload.sh "$TAG" dist/Nebula-Android-unsigned.apk', "draft", signed)
gone = sorted(line.split()[3] for line in asked.splitlines() if line.startswith("release delete-asset"))
check(code == 0 and gone == ["Nebula-Android.apk", "Nebula-Android.apk.sig", "SHA256SUMS"],
      "planted: a new unsigned app takes the signed app made from the old one away: %d %s %r" % (code, gone, out[-300:]))
# The notes are checked before the draft takes them: its own step, only for a release, ahead of the draft step.
def notes_faults(workflow):
    at = workflow.find("      - name: The notes are finished\n")
    draft = workflow.find("      - name: The draft release\n")
    step = workflow[at:draft] if 0 <= at < draft else ""
    wanted = ("if: steps.what.outputs.publish == 'true'\n", "shell: pwsh\n",
              './tools/release_check.ps1 -ReleaseNotes ".github/release-notes/$env:VERSION.md"\n', "exit $LASTEXITCODE\n")
    return [w.strip() for w in wanted if w not in step] + (["continue-on-error"] if "continue-on-error" in step else [])


check(not notes_faults(WORKFLOW), "release.yml checks the notes before the draft is made: %s" % notes_faults(WORKFLOW))
for planted, fault in (("no step", WORKFLOW.replace("name: The notes are finished", "name: Gone")),
                       ("a dropped exit code", WORKFLOW.replace("          exit $LASTEXITCODE\n      - name: The draft release",
                                                                "      - name: The draft release")),
                       ("no notes named", WORKFLOW.replace("-ReleaseNotes ", "-Path "))):
    check(notes_faults(fault), "planted: %s before the draft is refused" % planted)

draft_step = step_script("The draft release")
code, asked, _ = with_gh(draft_step, "none")
check(code == 0 and "release create v2.0.0" in asked, "the draft step creates a missing release as a draft: %d %r" % (code, asked))
code, asked, _ = with_gh(draft_step, "draft")
check(code == 0 and "release create" not in asked, "the draft step uses a draft that is there: %d %r" % (code, asked))
code, asked, _ = with_gh(draft_step, "published")
check(code == 1 and "release create" not in asked, "planted: the draft step refuses a published release: %d %r" % (code, asked))

# Release result, the check main can require: every pull request runs this workflow, and the Changes job says whether it
# builds. It builds on a tag or a run by hand, and on a pull request only when one of the files that make a release changed.
changes_step = step_script("Whether this run builds")
with tempfile.TemporaryDirectory(prefix="release-changes-") as folder:
    for what, event, files, builds in (("a tag", "push", "", "true"), ("a run by hand", "workflow_dispatch", "", "true"),
                                       ("release.yml", "pull_request", "README.md\n.github/workflows/release.yml", "true"),
                                       ("an action", "pull_request", ".github/actions/rt-spirv/action.yml", "true"),
                                       ("the Linux installer", "pull_request", "installer/linux/nebulacoop-launch", "true"),
                                       ("game code", "pull_request", "runtime/src/vendor_download.cpp\ndocs/BUILDING.md", "false"),
                                       ("Build's workflow", "pull_request", ".github/workflows/build.yml", "false")):
        out = pathlib.Path(folder) / "out"
        out.write_text("")
        head = 'git() { [ "$*" = "diff --name-only HEAD^1 HEAD" ] && printf "%s\\n" "$FILES"; }\n'
        env = dict(os.environ, GITHUB_EVENT_NAME=event, GITHUB_OUTPUT=str(out), FILES=files)
        done = subprocess.run([bash(), "-e", "-o", "pipefail", "-c", head + changes_step], cwd=folder, env=env, capture_output=True, text=True)
        check(done.returncode == 0 and out.read_text().strip() == "build=" + builds,
              "Changes on %s says build=%s: %d %r %s" % (what, builds, done.returncode, out.read_text(), done.stderr[-200:]))
result_job = job_text("result")
needs = re.search(r"needs: \[([^\]]*)\]", result_job)
needs = {n.strip() for n in needs.group(1).split(",")} if needs else set()
jobs = set(re.findall(r"^  ([a-z0-9-]+):\n", WORKFLOW.split("\njobs:\n", 1)[1], flags=re.M)) - {"result"}
check("name: Release result\n" in result_job and "if: ${{ !cancelled() }}" in result_job,
      "the result job is Release result and reports unless the run was cancelled")
MAC_JOBS = {"macos", "macos-intel", "check-mac", "sign-mac"}
check(needs == jobs - MAC_JOBS, "Release result waits for every job but the Mac app's: %s" % sorted(needs ^ (jobs - MAC_JOBS)))
judge = step_script("Every job but the Mac ones passed")
for what, listed, right in (("every job passed", "success Release\nskipped Sign the draft\nsuccess Release check (linux-x64)", True),
                            ("a Mac job failed", "success Release\nfailure Mac app\ncancelled Mac app on an Intel Mac\n"
                             "failure Denoiser plug-in (macos)\nfailure Release check (macos-universal)", True),
                            ("a Windows job failed", "success Release\nfailure Windows Setup", False),
                            ("a check was cancelled", "cancelled Release check (android)", False),
                            ("the Linux denoiser failed", "failure Denoiser plug-in (linux64)", False)):
    head = 'gh() { printf "%s\\n" "$JOBS"; }\n'
    env = dict(os.environ, JOBS=listed, GITHUB_REPOSITORY="owner/repo", GITHUB_RUN_ID="1", GH_TOKEN="x")
    done = subprocess.run([bash(), "-e", "-o", "pipefail", "-c", head + judge], env=env, capture_output=True, text=True)
    check((done.returncode == 0) == right, "Release result when %s: %d %s" % (what, done.returncode, (done.stdout + done.stderr)[-300:]))

if failures:
    print("release_workflow_test.py: FAILED:\n  " + "\n  ".join(failures))
    sys.exit(1)
print("release_workflow_test.py: pass")
