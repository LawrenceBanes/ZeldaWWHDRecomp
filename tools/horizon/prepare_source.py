#!/usr/bin/env python3
"""Fetch the pinned Horizon source revision and apply the WindCrafter embedding patch."""
import argparse
import subprocess
from pathlib import Path

ROOT = Path(__file__).resolve().parents[2]
REPOSITORY = "https://github.com/Kelly-Inc/horizon-ios.git"
REVISION = "cd2fbebaac98c43dcaa9492e139bc787617895ff"
PATCH = ROOT / "tools/horizon/horizon-windcrafter.patch"


def run(command):
    subprocess.run(command, check=True)


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("destination", type=Path)
    args = parser.parse_args()
    destination = args.destination.resolve()
    if destination.exists() and any(destination.iterdir()):
        parser.error("destination must be empty: %s" % destination)
    destination.parent.mkdir(parents=True, exist_ok=True)
    run(["git", "init", str(destination)])
    run(["git", "-C", str(destination), "remote", "add", "origin", REPOSITORY])
    run(["git", "-C", str(destination), "fetch", "--depth=1", "origin", REVISION])
    run(["git", "-C", str(destination), "checkout", "--detach", "FETCH_HEAD"])
    run(["git", "-C", str(destination), "apply", "--check", str(PATCH)])
    run(["git", "-C", str(destination), "apply", str(PATCH)])
    print("Prepared Horizon %s with the WindCrafter embedding patch" % REVISION)


if __name__ == "__main__":
    main()
