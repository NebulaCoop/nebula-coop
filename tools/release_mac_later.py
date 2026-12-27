#!/usr/bin/env python3
"""release_mac_later.py --repo OWNER/NAME [--dispatch REF]: whether a release still waits for its Mac app, and if so asks for it.

GitHub's Mac runners are often all taken: a job that gets none is cancelled after about 15 minutes ("The job was not acquired
by Runner"), and the release goes on without the Mac app (release.yml). .github/workflows/release-mac-later.yml runs this every
hour. It looks at the releases of the last DAYS days, newest first, and takes the first one that has the Windows Setup (the
release was built) and no Mac app (<prefix>-macOS.zip). Then, from the Release workflow's runs:
- a run that is not finished yet: wait (it may still bring the Mac app, and two runs would add it twice);
- the newest finished run that tried the Mac app for this tag (the tag's push, or a "Mac app for <tag>" run): its "Mac app" job
  never had a runner (cancelled or skipped without one): ask again; it ran and failed: say so and do not ask (that is a fault of
  the build, which an hour later is still there; Run workflow with mac_only tries again by hand).
With --dispatch REF it starts release.yml on REF with tag and mac_only; without, it only says what it would do.
It asks GitHub through the gh command (GH_TOKEN). Exit 0 unless gh fails.
"""
import argparse
import datetime
import json
import subprocess
import sys

DAYS = 7
WORKFLOW = "release.yml"
MAC_JOB = "Mac app"
GOING = {"queued", "in_progress", "waiting", "pending", "requested"}


def gh(*args):
    r = subprocess.run(["gh", *args], capture_output=True, text=True)
    if r.returncode != 0:
        raise RuntimeError("gh %s: %s" % (" ".join(args[:2]), (r.stderr or r.stdout).strip()[-300:]))
    return r.stdout


def prefix(tag):
    return "Nebula-Beta" if "-beta." in tag else "Nebula"


def waiting_release(releases, now):
    """The newest release that was built and has no Mac app yet, or None."""
    for release in sorted(releases, key=lambda r: r.get("created_at") or "", reverse=True):
        tag = release.get("tag_name") or ""
        if not tag.startswith("v"):
            continue
        made = datetime.datetime.fromisoformat(release["created_at"].replace("Z", "+00:00"))
        if now - made > datetime.timedelta(days=DAYS):
            continue
        names = {asset["name"] for asset in release.get("assets", [])}
        if "%s-Setup.exe" % prefix(tag) in names and "%s-macOS.zip" % prefix(tag) not in names:
            return tag
    return None


def for_tag(run, tag):
    """Whether a Release run built this tag's Mac app: the tag's push, or a run for its Mac app alone."""
    return ((run.get("event") == "push" and run.get("head_branch") == tag)
            or (run.get("event") == "workflow_dispatch" and run.get("display_title") == "Mac app for %s" % tag))


def decide(repo, now, ask=gh):
    """(tag or None, what to say): the tag whose Mac app to ask for, else None and why not."""
    tag = waiting_release(json.loads(ask("api", "repos/%s/releases?per_page=20" % repo)), now)
    if tag is None:
        return None, "no release of the last %d days waits for its Mac app" % DAYS
    runs = json.loads(ask("api", "repos/%s/actions/workflows/%s/runs?per_page=50" % (repo, WORKFLOW))).get("workflow_runs", [])
    going = [run for run in runs if run.get("status") in GOING and run.get("event") in ("push", "workflow_dispatch")]
    if going:
        return None, "%s waits for its Mac app; a Release run is going (%s): it is asked for after it" % (tag, going[0].get("html_url"))
    tried = sorted((run for run in runs if for_tag(run, tag)), key=lambda run: run.get("created_at") or "", reverse=True)
    if not tried:
        return None, "%s waits for its Mac app, but no Release run of it is among the newest: run release.yml with mac_only by hand" % tag
    last = tried[0]
    jobs = json.loads(ask("api", "repos/%s/actions/runs/%d/jobs?per_page=100" % (repo, last["id"]))).get("jobs", [])
    mac = [job for job in jobs if job.get("name") == MAC_JOB]
    if not mac:
        return tag, "%s waits for its Mac app; its last run (%s) has no Mac app job: asked again" % (tag, last.get("html_url"))
    job = mac[0]
    if job.get("conclusion") in ("cancelled", "skipped") and not job.get("runner_name"):
        return tag, "%s waits for its Mac app; its last try (%s) got no Mac runner: asked again" % (tag, job.get("html_url"))
    return None, ("%s waits for its Mac app; its last try (%s) ran and ended %s: it is not asked again by itself. Fix it, then "
                  "run release.yml with tag %s and mac_only" % (tag, job.get("html_url"), job.get("conclusion"), tag))


def main():
    p = argparse.ArgumentParser()
    p.add_argument("--repo", required=True)
    p.add_argument("--dispatch", metavar="REF", help="start release.yml on this branch for the tag found")
    a = p.parse_args()
    try:
        tag, said = decide(a.repo, datetime.datetime.now(datetime.timezone.utc))
        print("release_mac_later: " + said)
        if tag and a.dispatch:
            gh("api", "-X", "POST", "repos/%s/actions/workflows/%s/dispatches" % (a.repo, WORKFLOW), "-f", "ref=" + a.dispatch,
               "-f", "inputs[tag]=" + tag, "-f", "inputs[mac_only]=true")
            print("release_mac_later: started %s on %s for the Mac app of %s" % (WORKFLOW, a.dispatch, tag))
        elif tag:
            print("release_mac_later: (without --dispatch: nothing started)")
    except RuntimeError as e:
        print("release_mac_later: %s" % e)
        return 1
    return 0


if __name__ == "__main__":
    sys.exit(main())
