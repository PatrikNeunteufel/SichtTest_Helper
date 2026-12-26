#!/usr/bin/env python3
# =============================================================================
# gewichtung_autoupdate.py — git layer of the retest indicator
# =============================================================================
# Part of the tool Sichttest (docs/Specification.md §6.7).
# The paths come from the project file, not from the script.
#
# Runs as a git hook (post-commit: the fresh commit; post-merge:
# ORIG_HEAD..HEAD = the fetched range) and writes, per area, the newest commit
# that touched its `paths` patterns.
#
# What it reads:  <repo>/.sichttest/sichttest.project.json, key
#                 "weighting": { "manual": [ … ], "git": [ … ] }
#                 manual[i] is a manual file with "areas": { name: { "paths": [pattern] } },
#                 git[i] the file that is written for it. If git[i] is missing,
#                 nothing is written for manual[i].
#                 The German form is still read: sichttest.projekt.json,
#                 "gewichtung": { "hand": [ … ], "git": [ … ] }.
# What it writes: git[i] with "areas": { name: { changed, commit, file, commits } }.
#                 No weights — they are in the manual file. The file is local to
#                 the machine and does not belong in the repository (.gitignore).
#
# Usage:   python gewichtung_autoupdate.py [REV-RANGE]
#          without an argument = HEAD (one commit). As a hook it never disturbs: exit always 0.
# =============================================================================
import fnmatch
import json
import subprocess
import sys
from pathlib import Path

# The first one that exists counts.
PROJECT_FILES = (".sichttest/sichttest.project.json", ".sichttest/sichttest.projekt.json")


def git(*args: str) -> str:
    return subprocess.run(["git", *args], capture_output=True, text=True,
                          encoding="utf-8", check=True).stdout.strip()


def read(path: Path) -> dict:
    return json.loads(path.read_text(encoding="utf-8-sig"))


def main() -> int:
    repo = Path(git("rev-parse", "--show-toplevel"))
    project_path = next((repo / f for f in PROJECT_FILES if (repo / f).exists()), None)
    if not project_path:
        return 0
    project = read(project_path)
    weighting = project.get("weighting", project.get("gewichtung", {}))
    manual_files = weighting.get("manual", weighting.get("hand", []))
    git_files = weighting.get("git", [])

    # Commits of the range (default: only HEAD) with date and files.
    rev_range = sys.argv[1] if len(sys.argv) > 1 else None
    if rev_range:
        lines = git("log", "--format=%H\x1f%cI", rev_range).splitlines()
    else:
        lines = git("log", "-1", "--format=%H\x1f%cI", "HEAD").splitlines()
    commits = []
    for line in lines:
        if "\x1f" not in line:
            continue
        sha, time = line.split("\x1f", 1)
        files = git("diff-tree", "--no-commit-id", "--name-only", "-r",
                    "--root", sha).splitlines()
        commits.append((sha, time, files))

    for i, manual_file in enumerate(manual_files):
        if i >= len(git_files):
            continue   # no file named for the git layer
        manual_path = repo / manual_file
        target_path = repo / git_files[i]
        if not manual_path.exists():
            continue
        areas = read(manual_path).get("areas", {})

        auto = {"_description": "Written automatically (git hook, "
                                "gewichtung_autoupdate.py): per area the newest "
                                "commit that touched its paths patterns from the "
                                "manual file. Do not edit; local to the machine.",
                "areas": {}}
        if target_path.exists():
            try:
                auto = read(target_path)
                auto.setdefault("areas", {})
            except Exception:
                pass

        changed = False
        for sha, time, files in commits:
            for name, area in areas.items():
                patterns = area.get("paths", [])
                match = next((f for f in files
                              for p in patterns if fnmatch.fnmatch(f, p)), None)
                if not match:
                    continue
                entry = auto["areas"].get(name, {})
                if time > entry.get("changed", ""):
                    entry["changed"] = time           # full ISO time stamp
                    entry["commit"] = sha[:10]
                    entry["file"] = match             # one example
                entry["commits"] = int(entry.get("commits", 0)) + 1
                auto["areas"][name] = entry
                changed = True

        if changed:
            target_path.parent.mkdir(parents=True, exist_ok=True)
            target_path.write_text(json.dumps(auto, indent=2, ensure_ascii=False)
                                   + "\n", encoding="utf-8")
    return 0


if __name__ == "__main__":
    try:
        sys.exit(main())
    except Exception:
        sys.exit(0)   # a hook must never disturb
