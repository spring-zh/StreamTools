"""Version-tag release helpers. Local validate/prepare never contact GitHub."""
import argparse
import hashlib
import json
from pathlib import Path
import re
import shutil
import subprocess
import zipfile


def validate_tag(tag):
    # Intentionally support a small, filename-safe version convention.
    number = r"(?:0|[1-9][0-9]*)"
    if not re.fullmatch(rf"v{number}\.{number}\.{number}(?:-(?:alpha|beta|rc)\.{number})?", tag):
        raise ValueError("Tag must be v1.2.3 or v1.2.3-alpha.1 / -beta.1 / -rc.1")
    return "-" in tag


def sha256(path):
    digest = hashlib.sha256()
    with path.open("rb") as stream:
        for block in iter(lambda: stream.read(1024 * 1024), b""):
            digest.update(block)
    return digest.hexdigest()


def prepare(tag, run_number, artifacts, output):
    validate_tag(tag)
    if output.exists() and any(output.iterdir()):
        raise ValueError("Release output must be empty; refusing to overwrite files")
    platforms = {
        "windows-x64": ("BitScope-windows-x64.zip", "build-manifest.json"),
        "macOS-arm64": ("BitScope.zip", "build-manifest.json", "smoke-tests.json",
                        "dependencies.json", "homebrew-versions.txt", "使用说明.txt"),
        "macOS-x86_64": ("BitScope.zip", "build-manifest.json", "smoke-tests.json",
                         "dependencies.json", "homebrew-versions.txt", "使用说明.txt"),
    }
    copies = []
    for platform, filenames in platforms.items():
        folder = artifacts / f"BitScope-{platform}-{run_number}"
        for filename in filenames:
            source = folder / filename
            if not source.is_file() or source.is_symlink() or source.stat().st_size == 0:
                raise ValueError(f"Missing or invalid tested artifact: {source}")
            suffix = ".zip" if filename.endswith(".zip") else "-" + filename
            if suffix == ".zip" and not zipfile.is_zipfile(source):
                raise ValueError(f"Invalid package ZIP: {source}")
            copies.append((source, output / f"BitScope-{tag}-{platform}{suffix}"))
    output.mkdir(parents=True, exist_ok=True)
    for source, destination in copies:
        # Do not unpack/recompress: preserve signed app bytes and executable modes.
        shutil.copyfile(source, destination)
    checksums = "".join(f"{sha256(path)}  {path.name}\n" for _, path in sorted(copies))
    (output / "SHA256SUMS.txt").write_text(checksums, encoding="utf-8")
    return sorted(path for _, path in copies) + [output / "SHA256SUMS.txt"]


def gh(*args):
    return subprocess.run(["gh", *args], check=True, text=True, capture_output=True).stdout


def publish(tag, repo, commit, output):
    prerelease = validate_tag(tag)
    if not re.fullmatch(r"[0-9a-f]{40}", commit):
        raise ValueError("Expected the full checked-out commit SHA")
    assets = sorted(output.iterdir())
    expected_zips = {f"BitScope-{tag}-{platform}.zip" for platform in
                     ("windows-x64", "macOS-arm64", "macOS-x86_64")}
    if not expected_zips.issubset({p.name for p in assets}) or not (output / "SHA256SUMS.txt").is_file():
        raise ValueError("All three platform ZIPs and SHA256SUMS.txt are required")
    for asset in assets:
        if not asset.is_file() or asset.is_symlink() or asset.stat().st_size == 0:
            raise ValueError(f"Invalid release asset: {asset}")
    # Pagination includes drafts and does not mistake permission/network errors for absence.
    existing = gh("api", "--paginate", f"repos/{repo}/releases", "--jq",
                  f".[] | select(.tag_name == {json.dumps(tag)})").strip()
    marker = f"<!-- bitscope-release:{tag}:{commit} -->"
    if existing:
        release = json.loads(existing)
        if not release["draft"]:
            raise ValueError("Release already published; refusing to overwrite it. Use a new version tag.")
        if marker not in (release.get("body") or ""):
            raise ValueError("Existing draft was not created by this workflow for this commit; refusing to overwrite")
    else:
        notes = (f"{marker}\n\nSource commit: `{commit}`\n\n"
                 "下载对应系统的 ZIP，完整解压后运行。macOS arm64 面向 Apple Silicon，"
                 "x86_64 面向 Intel。Windows 包面向 x64。\n\n"
                 "macOS 使用 ad-hoc 签名，未做 Apple 公证；Windows 未签名。"
                 "系统可能提示安全警告，请确认来源可信，不要关闭系统安全保护。"
                 "最低 macOS 版本见对应使用说明；Windows 运行库说明见包内 README。\n\n"
                 "SHA256SUMS.txt 包含下载文件校验值；各平台构建清单及测试记录附后。")
        gh("release", "create", tag, "--repo", repo, "--verify-tag", "--target", commit,
           "--draft", "--title", f"BitScope {tag}", "--generate-notes", "--notes", notes,
           f"--prerelease={'true' if prerelease else 'false'}")
    # Only our unpublished draft can be replaced on retry. Never mutate a public release.
    gh("release", "upload", tag, *[str(p.resolve()) for p in assets], "--repo", repo, "--clobber")
    gh("release", "edit", tag, "--repo", repo, "--verify-tag", "--draft=false",
       f"--prerelease={'true' if prerelease else 'false'}")
    print(gh("release", "view", tag, "--repo", repo, "--json", "url", "--jq", ".url").strip())


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    commands = parser.add_subparsers(dest="command", required=True)
    for name in ("validate", "prepare", "publish"):
        command = commands.add_parser(name)
        command.add_argument("--tag", required=True)
        if name == "prepare":
            command.add_argument("--run-number", required=True)
            command.add_argument("--artifacts", type=Path, required=True)
        if name == "publish":
            command.add_argument("--repo", required=True)
            command.add_argument("--commit", required=True)
        if name != "validate":
            command.add_argument("--output", type=Path, required=True)
    args = parser.parse_args()
    if args.command == "validate":
        validate_tag(args.tag)
        print(f"Valid release tag: {args.tag}")
    elif args.command == "prepare":
        prepare(args.tag, args.run_number, args.artifacts, args.output)
    else:
        publish(args.tag, args.repo, args.commit, args.output)


if __name__ == "__main__":
    try:
        main()
    except subprocess.CalledProcessError as error:
        raise SystemExit(f"GitHub command failed ({error.returncode}): {error.stderr or error.stdout}")
