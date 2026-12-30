"""Validate the version and assemble exactly the bytes that passed installation tests."""
import argparse
import json
from pathlib import Path
import re
import subprocess as sp
import tarfile
import tomllib

from package import APP, ARCHES, DATA, LICENSE, PACKAGES, ROOT, SITE, VERSION, filenames, portable_name
from sources import checked, sha


def notes(tag):
    if tag != f"v{VERSION}" or not re.fullmatch(r"v\d+\.\d+\.\d+", tag):
        raise ValueError(f"Expected v{VERSION}")
    for folder in (ROOT, ROOT / "text"):
        meta = tomllib.loads((folder / "Cargo.toml").read_text())["package"]
        lock = tomllib.loads((folder / "Cargo.lock").read_text())["package"]
        if meta["version"] != VERSION or not any(p["name"] == meta["name"] and p["version"] == VERSION for p in lock):
            raise ValueError(f"Version mismatch in {folder}")
    sections = re.split(r"^##[ \t]+(.+)$", (ROOT / "CHANGELOG.md").read_text(), flags=re.M)
    matches = [body.strip() for title, body in zip(sections[1::2], sections[2::2])
               if re.fullmatch(rf"(?:\[v?{re.escape(VERSION)}\]|v?{re.escape(VERSION)})(?:\s+.*)?", title)]
    if len(matches) != 1 or not matches[0]:
        raise ValueError(f"Expected one nonempty changelog section for {tag}")
    # A release page doesn't know where the repository's own files are.
    return re.sub(r"\]\((?!https?:|#)", f"]({SITE}/blob/{tag}/", matches[0]) + "\n"


def expected(arch):
    files = {portable_name(arch)}
    for name in PACKAGES:
        if name != DATA or arch == "x86_64":
            files.update(filenames(name, "any" if name == DATA else arch))
    return files


def sbom(inventories):
    root = {"name": APP, "type": "application", "version": VERSION, "bom-ref": APP,
            "externalReferences": [{"type": "vcs", "url": f"{SITE}/tree/v{VERSION}"}]}
    if LICENSE:
        root["licenses"] = [{"expression": LICENSE}]
    rows, graph = {}, {}
    for path in inventories:
        data = json.loads(path.read_text())
        for key, row in data["components"].items():
            if rows.setdefault(key, row) != row:
                raise ValueError(f"Inconsistent input: {key}")
        for key, deps in data["dependencies"].items():
            graph.setdefault(key, set()).update(deps)
    if graph.keys() != set(rows) | {APP} or any(d - graph.keys() for d in graph.values()):
        raise ValueError("Incomplete SBOM graph")
    return {"bomFormat": "CycloneDX", "specVersion": "1.6", "version": 1,
            "metadata": {"component": root}, "components": list(rows.values()),
            "dependencies": [{"ref": key, "dependsOn": sorted(deps)} for key, deps in graph.items()]}


def prepare(assets, records):
    arches = list(ARCHES)[:2]
    diff = set.union(*(expected(arch) for arch in arches)) ^ {f.name for f in assets.iterdir()}
    if diff:
        raise ValueError(f"Missing or unexpected assets: {sorted(diff)}")
    for arch in arches:
        with tarfile.open(assets / portable_name(arch)) as tar:
            header = tar.extractfile(APP).read(20)
            if header[:6] != b"\x7fELF\x02\x01" or int.from_bytes(header[18:], "little") != {"aarch64": 183, "x86_64": 62}[arch]:
                raise ValueError(f"Wrong portable architecture: {arch}")
            if not tar.getmember("THIRD-PARTY.txt").size:
                raise ValueError("Missing notices")
    report = sbom([records / arch / "inventory.json" for arch in arches])
    (assets / f"{APP}.cdx.json").write_text(json.dumps(report, indent=2) + "\n")
    sums = "".join(f"{sha(f)}  {f.name}\n" for f in sorted(assets.iterdir()))
    (assets / "SHA256SUMS").write_text(sums)


def previous(out):
    def gh(*args):
        return sp.check_output(["gh", *args], text=True, timeout=180)

    releases = json.loads(gh("api", "--paginate", "--slurp", "repos/{owner}/{repo}/releases?per_page=100"))
    versions = [r["tag_name"][1:] for page in releases for r in page
                if not r["draft"] and not r["prerelease"] and re.fullmatch(r"v\d+\.\d+\.\d+", r["tag_name"])]
    def number(v):
        return tuple(map(int, v.split(".")))

    out.mkdir()
    old = max((v for v in versions if number(v) < number(VERSION)), key=number, default=None)
    if old is None:
        if VERSION != "0.1.0":
            raise ValueError("No previous public release for the upgrade test")
        print("First public release. No published predecessor.")
        return
    gh("release", "download", "v" + old, "-D", out, "-p", "SHA256SUMS", "-p", "*.deb",
       "-p", "*.rpm", "-p", "*.pkg.tar.zst")
    sums = {name: digest for digest, name in (row.split() for row in (out / "SHA256SUMS").read_text().splitlines())}
    for path in out.iterdir():
        if path.name != "SHA256SUMS":
            checked(path, sums[path.name])
    (out / "version").write_text(old + "\n")


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("tag")
    parser.add_argument("--assets", type=Path)
    parser.add_argument("--records", type=Path)
    parser.add_argument("--previous", type=Path)
    parser.add_argument("--notes", type=Path)
    args = parser.parse_args()
    body = notes(args.tag)
    if args.notes:
        args.notes.write_text(body)
    if args.previous:
        previous(args.previous)
    if args.assets:
        prepare(args.assets, args.records)
