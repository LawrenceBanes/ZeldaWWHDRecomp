#!/usr/bin/env python3
"""Create and verify a private, game-specific index for Files/Documents/game."""
import argparse
import hashlib
import json
from pathlib import Path


def _files(root: Path):
    root = root.resolve(strict=True)
    if not root.is_dir() or root.is_symlink():
        raise ValueError("game root must be a real directory")
    result = []
    for path in root.rglob("*"):
        if path.is_symlink():
            raise ValueError("game asset tree may not contain symlinks: " + str(path.relative_to(root)))
        if path.is_file():
            rel = path.relative_to(root).as_posix()
            result.append((rel, path))
    result.sort()
    required = {"code/cking.rpx", "meta/meta.xml"}
    if not required.issubset({rel for rel, _ in result}) or not (root / "content").is_dir():
        raise ValueError("game tree needs code/cking.rpx, content/, and meta/meta.xml")
    return root, result


def _tree_digest(entries):
    digest = hashlib.sha256()
    for item in entries:
        digest.update(item["path"].encode("utf-8"))
        digest.update(b"\0")
        digest.update(str(item["size"]).encode("ascii"))
        digest.update(b"\0")
        digest.update(item["sha256"].encode("ascii"))
        digest.update(b"\n")
    return digest.hexdigest()


def build_index(game_root: Path, expected_rpx_sha256: str, region: str = "USA"):
    root, files = _files(game_root)
    entries = []
    total = 0
    for rel, path in files:
        digest = hashlib.sha256()
        with path.open("rb") as stream:
            for block in iter(lambda: stream.read(8 * 1024 * 1024), b""):
                digest.update(block)
        size = path.stat().st_size
        entries.append({"path": rel, "size": size, "sha256": digest.hexdigest()})
        total += size
    actual_rpx = next(item["sha256"] for item in entries if item["path"] == "code/cking.rpx")
    if actual_rpx != expected_rpx_sha256:
        raise ValueError("code/cking.rpx SHA-256 does not match Guest.framework")
    return {
        "format_version": 1,
        "region": region,
        "rpx_sha256": actual_rpx,
        "file_count": len(entries),
        "total_bytes": total,
        "tree_sha256": _tree_digest(entries),
        "files": entries,
    }


def verify_index(game_root: Path, index):
    root, files = _files(game_root)
    expected = index.get("files")
    if index.get("format_version") != 1 or not isinstance(expected, list):
        raise ValueError("unsupported or malformed external game asset index")
    if index.get("file_count") != len(expected) or index.get("total_bytes") != sum(x.get("size", -1) for x in expected):
        raise ValueError("asset index count or total size is inconsistent")
    if index.get("tree_sha256") != _tree_digest(expected):
        raise ValueError("asset index tree digest is invalid")
    if [rel for rel, _ in files] != [item.get("path") for item in expected]:
        raise ValueError("external game file list differs from the indexed version")
    for (rel, path), item in zip(files, expected):
        if item.get("size") != path.stat().st_size:
            raise ValueError("external game asset size mismatch: " + rel)
        digest = hashlib.sha256()
        with path.open("rb") as stream:
            for block in iter(lambda: stream.read(8 * 1024 * 1024), b""):
                digest.update(block)
        if item.get("sha256") != digest.hexdigest():
            raise ValueError("external game asset SHA-256 mismatch: " + rel)
    rpx = next((item for item in expected if item.get("path") == "code/cking.rpx"), None)
    if not rpx or rpx.get("sha256") != index.get("rpx_sha256"):
        raise ValueError("asset index RPX identity is inconsistent")
    return True


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    sub = parser.add_subparsers(dest="command", required=True)
    create = sub.add_parser("create")
    create.add_argument("--game-root", type=Path, required=True)
    create.add_argument("--rpx-sha256", required=True)
    create.add_argument("--region", default="USA")
    create.add_argument("--output", type=Path, required=True)
    verify = sub.add_parser("verify")
    verify.add_argument("--game-root", type=Path, required=True)
    verify.add_argument("--manifest", type=Path, required=True)
    args = parser.parse_args()
    if args.command == "create":
        manifest = build_index(args.game_root, args.rpx_sha256, args.region)
        args.output.write_text(json.dumps(manifest, indent=2, sort_keys=True) + "\n", encoding="utf-8")
        print("indexed %d files (%d bytes), tree SHA-256 %s" % (
            manifest["file_count"], manifest["total_bytes"], manifest["tree_sha256"]))
    else:
        manifest = json.loads(args.manifest.read_text(encoding="utf-8"))
        verify_index(args.game_root, manifest)
        print("external game assets verified")


if __name__ == "__main__":
    main()
