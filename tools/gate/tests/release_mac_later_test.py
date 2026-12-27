"""release_mac_later_test.py: which release's Mac app is asked for again, and when (tools/release_mac_later.py).

python -X utf8 -I tools/gate/tests/release_mac_later_test.py

tools/release_mac_later.decide with GitHub's answers made up: a release of the last 7 days with the Windows Setup and no Mac
app whose last try got no Mac runner is asked for again; one that has the Mac app, has no Setup (it was not built), is older,
or whose last try ran and failed is not; nothing is asked while a Release run is going. The workflow runs it every hour and
after a tag's Release run, and starts release.yml on the default branch. Exit 0 when every case holds.
"""
import datetime
import json
import pathlib
import re
import sys

HERE = pathlib.Path(__file__).resolve().parent
TREE = HERE.parents[2]
sys.path.insert(0, str(TREE / "tools"))
failures = []


def check(ok, what):
    if not ok:
        failures.append(what)


try:
    import release_mac_later
except ImportError:
    release_mac_later = None
check(release_mac_later is not None, "tools/release_mac_later.py exists")

NOW = datetime.datetime(2026, 12, 27, 12, 0, tzinfo=datetime.timezone.utc)
FULL = ["Nebula-Setup.exe", "Nebula-Setup.exe.sig", "Nebula-Linux-x64.tar.gz", "Nebula-Android.apk", "SHA256SUMS"]


def release(tag, assets, made="2026-12-27T02:00:00Z"):
    return {"tag_name": tag, "created_at": made, "assets": [{"name": n} for n in assets]}


def run(rid, event, status="completed", branch="main", title="", made="2026-12-27T02:00:00Z"):
    return {"id": rid, "event": event, "status": status, "head_branch": branch, "display_title": title, "created_at": made,
            "html_url": "https://github.com/o/r/actions/runs/%d" % rid}


def mac(conclusion, runner=""):
    return {"name": "Mac app", "conclusion": conclusion, "runner_name": runner, "html_url": "https://github.com/o/r/job/1"}


def ask_with(releases, runs, jobs):
    asked = []

    def ask(*args):
        asked.append(args)
        path = args[1]
        if "/releases?" in path:
            return json.dumps(releases)
        if "/workflows/release.yml/runs" in path:
            return json.dumps({"workflow_runs": runs})
        m = re.search(r"/runs/(\d+)/jobs", path)
        if m:
            return json.dumps({"jobs": jobs.get(int(m.group(1)), [])})
        raise AssertionError(path)
    return ask, asked


if release_mac_later is not None:
    decide = release_mac_later.decide
    tag_push = run(1, "push", branch="v2.0.0")
    not_acquired = {1: [mac("cancelled")]}
    cases = (
        ("no Mac runner for the tag's run: asked again", [release("v2.0.0", FULL)], [tag_push], not_acquired, "v2.0.0"),
        ("a beta's Mac app", [release("v2.1.0-beta.1", [n.replace("Nebula-", "Nebula-Beta-") for n in FULL])],
         [run(1, "push", branch="v2.1.0-beta.1")], not_acquired, "v2.1.0-beta.1"),
        ("a Mac job skipped without a runner", [release("v2.0.0", FULL)], [tag_push], {1: [mac("skipped")]}, "v2.0.0"),
        ("the last Mac-only run got no runner either", [release("v2.0.0", FULL)],
         [tag_push, run(2, "workflow_dispatch", title="Mac app for v2.0.0", made="2026-12-27T05:00:00Z")],
         {1: [mac("failure", "GitHub Actions 7")], 2: [mac("cancelled")]}, "v2.0.0"),
        ("planted: a release that has its Mac app", [release("v2.0.0", FULL + ["Nebula-macOS.zip"])], [tag_push], not_acquired, None),
        ("planted: a release that was not built (no Setup)", [release("v2.0.0", ["SHA256SUMS"])], [tag_push], not_acquired, None),
        ("planted: a release older than a week", [release("v2.0.0", FULL, made="2026-12-10T00:00:00Z")], [tag_push], not_acquired, None),
        ("planted: a Mac build that ran and failed", [release("v2.0.0", FULL)], [tag_push], {1: [mac("failure", "GitHub Actions 7")]}, None),
        ("planted: a Mac build that ran and timed out", [release("v2.0.0", FULL)], [tag_push], {1: [mac("cancelled", "GitHub Actions 7")]}, None),
        ("planted: a Release run still going", [release("v2.0.0", FULL)],
         [tag_push, run(2, "workflow_dispatch", status="in_progress", title="Mac app for v2.0.0")], not_acquired, None),
        ("a pull request's dry run going does not hold it", [release("v2.0.0", FULL)],
         [tag_push, run(3, "pull_request", status="in_progress")], not_acquired, "v2.0.0"),
        ("planted: no run of the tag to judge by", [release("v2.0.0", FULL)], [run(3, "push", branch="v1.0.6")], not_acquired, None),
        ("the newest release that waits", [release("v2.0.0", FULL), release("v2.0.1", FULL, made="2026-12-27T08:00:00Z")],
         [run(4, "push", branch="v2.0.1"), tag_push], {4: [mac("cancelled")], 1: [mac("failure", "x")]}, "v2.0.1"),
        ("not a v tag", [release("nightly", FULL)], [run(1, "push", branch="nightly")], not_acquired, None),
    )
    for what, releases, runs, jobs, wanted in cases:
        ask, asked = ask_with(releases, runs, jobs)
        tag, said = decide("o/r", NOW, ask)
        check(tag == wanted, "%s: %r (%s)" % (what, tag, said))
        check(not any("POST" in a or "dispatches" in " ".join(a) for a in asked), "%s: decide starts nothing" % what)
    _, said = decide("o/r", NOW, ask_with([release("v2.0.0", FULL)], [tag_push], {1: [mac("failure", "GitHub Actions 7")]})[0])
    check("mac_only" in said and "v2.0.0" in said, "a failed Mac build says how to try again by hand: %s" % said)

workflow = (TREE / ".github" / "workflows" / "release-mac-later.yml").read_text(encoding="utf-8")
check(re.search(r"(?m)^  schedule:\n    - cron: '\d+ \* \* \* \*'$", workflow), "the workflow looks every hour")
check("workflows: [Release]" in workflow and "github.event.workflow_run.event == 'push'" in workflow,
      "the workflow looks after a tag's Release run")
check('tools/release_mac_later.py --repo "$GITHUB_REPOSITORY" --dispatch "$MAIN"' in workflow and "actions: write" in workflow,
      "the workflow starts release.yml")
release_yml = (TREE / ".github" / "workflows" / "release.yml").read_text(encoding="utf-8")
check("format('Mac app for {0}', inputs.tag)" in release_yml and "      mac_only:\n" in release_yml,
      "release.yml takes mac_only and names those runs as release_mac_later.py looks for them")
check("inputs[mac_only]=true" in (TREE / "tools" / "release_mac_later.py").read_text(encoding="utf-8"), "the script asks for the Mac app alone")

if failures:
    print("release_mac_later_test.py: FAILED:\n  " + "\n  ".join(failures))
    sys.exit(1)
print("release_mac_later_test.py: pass")
