"""Verify build inputs and record what went into each worker."""
import hashlib
import json
import os
from pathlib import Path
import platform
import re
import subprocess as sp
import sys
import tarfile
import tomllib
from urllib.parse import quote
import xml.etree.ElementTree as ET

ROOT = Path(__file__).resolve().parents[1]
VERSION = tomllib.loads((ROOT / "Cargo.toml").read_text())["package"]["version"]
SITE = "https://github.com/clover1417/lunar-solar"
LIBS = tomllib.loads((ROOT / "packaging/libraries.toml").read_text())
TEXT = {"leptonlib", "tesseract", "libjpeg-turbo"}
COOKIE = dict(url="https://raw.githubusercontent.com/rust-bakery/cookie-factory/"
              "d36b805dbd7dd65f2df947235c5bcc573afe2c76/LICENSES/MIT.txt",
              sha256="d09216dc1ea5f273997667935a8d6514d80f00b89fb6954ecc3a43e0a6e360de")


def sha(path):
    with path.open("rb") as stream:
        return hashlib.file_digest(stream, "sha256").hexdigest()


def checked(path, digest):
    if sha(path) != digest:
        raise ValueError(f"SHA-256 mismatch for {path}")
    return path


def download(cache, item):
    path = cache / item["url"].split("/")[-1]
    if not path.exists():
        sp.run(["curl", "-fLsS", "--proto", "=https", "--retry", "3", "--max-time", "180",
                "-o", path, item["url"]], check=True)
    return checked(path, item["sha256"])


def fetch(work, cache):
    cache.mkdir(parents=True, exist_ok=True)
    download(cache, COOKIE)
    for name, item in LIBS.items():
        archive = download(cache, item)
        dest = work / name
        dest.mkdir(parents=True)
        sp.run(["tar", "xf", archive, "--no-same-owner", "--strip-components=1", "-C", dest], check=True)


def component(name, version, license, url, digest=None, kind="library", cargo=False):
    ref = f"pkg:{'cargo' if cargo else 'generic'}/{name}@{quote(version)}"
    row = {"type": kind, "name": name, "version": version, "bom-ref": ref, "purl": ref,
           "externalReferences": [{"type": "distribution", "url": url}]}
    if license:
        row["licenses"] = [{"expression": license.replace("/", " OR ")}]
    if digest:
        row["hashes"] = [{"alg": "SHA-256", "content": digest}]
    return row


def notice(row, texts):
    license = row["licenses"][0]["expression"]
    link = row["externalReferences"][0]["url"]
    result = [f"{row['name']} {row['version']} ({license})", link]
    if "hashes" in row:
        result.append("SHA256: " + row["hashes"][0]["content"])
    return "\n".join(result + ["", *texts, ""])


def crates(folder, cache, sources, add):
    cargo = Path(os.environ.get("CARGO_HOME", Path.home() / ".cargo"))
    lock = tomllib.loads((folder / "Cargo.lock").read_text())
    sums = {(p["name"], p["version"]): p["checksum"] for p in lock["package"] if "checksum" in p}
    target = f"{platform.machine()}-unknown-linux-gnu"
    meta = json.loads(sp.check_output(["cargo", "metadata", "--format-version=1", "--locked",
                                       "--offline", "--filter-platform", target], cwd=folder))
    graph = {n["id"]: n["dependencies"] for n in meta["resolve"]["nodes"]}
    ids, notices = {}, []
    for p in meta["packages"]:
        if not p["source"]:
            continue
        name, v = p["name"], p["version"]
        base = f"{name}-{v}"
        registry = Path(p["manifest_path"]).parent.parent.name
        digest = sums[name, v]
        archive = checked(cargo / "registry/cache" / registry / f"{base}.crate", digest)
        sources.add(archive)
        url = f"https://static.crates.io/crates/{name}/{base}.crate"
        row = component(name, v, p["license"], url, digest, cargo=True)
        ids[p["id"]] = add(row)
        with tarfile.open(archive) as tar:
            texts = [tar.extractfile(m).read().decode(errors="replace") for m in tar
                     if m.isfile() and re.fullmatch(re.escape(base) +
                        r"/(?:unlicense|licen[sc]e|copying|copyright|notice)[^/]*", m.name, re.I)]
        if not texts and name == "cookie-factory":
            texts = [download(cache, COOKIE).read_text()]
        if not texts and name == "drm-fourcc" and p["license"] == "MIT":
            mit = download(cache, COOKIE).read_text().split("\n\n", 1)[1]
            texts = [", ".join(p["authors"]) + "\n\n" + mit]
        if not texts and name == "ffmpeg-sys-next" and p["license"] == "WTFPL":
            # ffmpeg-next includes the same license in this worker's notices.
            texts = ["WTFPL, see ffmpeg-next."]
        if not texts:
            raise ValueError(f"Missing notice for {base}")
        notices.append(notice(row, texts))
    deps = {ids[k]: {ids[d] for d in ds} for k, ds in graph.items() if k in ids}
    return notices, deps, {ids[d] for d in graph[meta["resolve"]["root"]]}


def inventory(work, cache, out):
    out.mkdir(parents=True)
    rows, edges = {}, {}
    sources = {download(cache, COOKIE)}
    notices = {"lunar-text": [], "solar-record": []}

    def add(row):
        key = row["bom-ref"]
        rows[key] = row
        edges.setdefault(key, set())
        return key

    refs = {}
    for name, item in LIBS.items():
        sources.add(download(cache, item))
        row = component(name, item["version"], item["license"], item["url"], item["sha256"])
        if item.get("build_only"):
            row.update(type="application", scope="excluded")
        refs[name] = add(row)
        texts = []
        for file in item["notices"]:
            data = (work / name / file).read_text(errors="replace")
            if file.endswith(".h"):
                data = data[:data.index("*/") + 2]
            texts.append(data)
        targets = {"lunar-text" if name in TEXT else "solar-record"}
        if name == "rust-std":
            targets = {"lunar-solar", "lunar-text", "solar-record"}
        if name == "openh264":
            targets.add("lunar-playback")
        for target in targets:
            notices.setdefault(target, []).append(notice(row, texts))
    for parent, children in {
        "ffmpeg": ["x264", "x265", "svt-av1", "openh264", "nv-codec-headers", "Vulkan-Headers", "libplacebo"],
        "libplacebo": ["glslang", "fast_float", "Vulkan-Headers", "meson"],
        "tesseract": ["leptonlib"], "leptonlib": ["libjpeg-turbo"],
    }.items():
        edges[refs[parent]].update(refs[n] for n in children)
    rust = sp.check_output(["rustc", "--version"], text=True).split()[1]
    if rust != LIBS["rust-std"]["version"]:
        raise ValueError(f"Wrong Rust toolchain: {rust}")
    edges["lunar-playback"] = {refs["openh264"]}
    for folder, package in [(".", "lunar-solar"), ("text", "lunar-text"), ("recorder", "solar-record")]:
        texts, graph, direct = crates(ROOT / folder, cache, sources, add)
        for key, deps in graph.items():
            edges[key].update(deps)
        edges.setdefault(package, set()).update(direct | {refs["rust-std"]})
        notices[package].extend(texts)
    prior = component("wl-screenrec", "0.3.3", "Apache-2.0",
                      "https://github.com/rosalyntg/wl-screenrec/tree/v0.3.3")
    notices["solar-record"].append(notice(prior, ["Modified for Solar. See recorder."]))
    edges["solar-record"].update([refs["ffmpeg"], add(prior)])
    edges["lunar-text"].add(refs["tesseract"])
    notices["solar"] = []
    for xml in sorted((ROOT / "capture/protocols").glob("*.xml")):
        tree = ET.parse(xml)
        license = "LicenseRef-Wayland-HPND" if xml.stem == "ext-foreign-toplevel-list-v1" else "MIT"
        row = component(xml.stem, tree.find("interface").get("version"), license,
                        f"{SITE}/raw/v{VERSION}/capture/protocols/{xml.name}", sha(xml), "file")
        edges.setdefault("solar", set()).add(add(row))
        notices["solar"].append(notice(row, [tree.findtext("copyright")]))
    model = ROOT / "text/models/lunar.traineddata"
    row = component("lunar-ocr-data", VERSION, "Apache-2.0",
                    f"{SITE}/raw/v{VERSION}/text/models/{model.name}", sha(model), "machine-learning-model")
    edges["lunar-text"].add(add(row))
    for package, sections in notices.items():
        (out / f"{package}.txt").write_text("\n".join(sections))
    for package in notices.keys() - {"lunar-solar"}:
        rows[package] = {"type": "application", "name": package, "version": VERSION, "bom-ref": package}
        edges["lunar-solar"].add(package)
    graph = {k: sorted(v) for k, v in edges.items()}
    (out / "inventory.json").write_text(json.dumps({"components": rows, "dependencies": graph}, sort_keys=True))
    with tarfile.open(out / "inputs.tar", "w") as tar:
        for path in sorted(sources):
            tar.add(path, arcname="inputs/" + path.name)


if __name__ == "__main__":
    command, *paths = sys.argv[1:]
    {"fetch": fetch, "inventory": inventory}[command](*(Path(p).resolve() for p in paths))
