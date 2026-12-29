"""Find security fixes newer than the sources used in our Linux binaries."""
import json
import os
from pathlib import Path
import re
import subprocess
import tomllib

from sources import LIBS, ROOT

TRACKER = "https://security-tracker.debian.org/tracker"
FFMPEG = "https://ffmpeg.org/security.html"
SECURITY = re.compile(r"\b(?:CVE-\d{4}-\d+|GHSA-\S+|security|vulnerabilit\w*|out.of.bounds|use.after.free|"
                      r"buffer overflow|heap overflow|memory corruption|denial of service)\b", re.I)
DEBIAN = {"Vulkan-Headers": "vulkan-headers", "fast_float": "fast-float", "rust-std": "rustc"}


def fetch(url, query=None):
    args = ["curl", "--proto", "=https", "--max-time", "80", "--retry", "2", "-fsSL", "--compressed"]
    if url.startswith("https://api.github.com/") and "GH_TOKEN" in os.environ:
        args += ["-H", "Authorization: Bearer " + os.environ["GH_TOKEN"]]
    if query:
        args += ["-H", "Content-Type: application/json", "--data-binary", "@-"]
    return subprocess.check_output([*args, url], input=json.dumps(query) if query else None,
                                   text=True, timeout=260)


def number(version):
    # Compare upstream versions. Debian epochs and packaging revisions are local.
    match = re.match(r"^(?:\d+:)?[nv]?(\d+(?:\.\d+)+)", version)
    if not match:
        return ()
    parts = list(map(int, match[1].split(".")))
    while parts and not parts[-1]:
        parts.pop()
    return tuple(parts)


def tracker(data, pins):
    if not data.get("ffmpeg"):
        raise ValueError("Empty advisory index")
    for name, item in pins.items():
        package = DEBIAN.get(name, name)
        for cve, row in data.get(package, {}).items():
            entry = row["releases"].get("sid", {})
            fixed = entry.get("fixed_version", "")
            if entry.get("status") == "resolved" and number(fixed) > number(item["version"]):
                yield f'{name} {item["version"]}: Debian lists {fixed} for {cve}. {TRACKER}/{cve}'


def ffmpeg(page, version):
    sections = re.split(r"<h3>([\d.]+)</h3>", page, flags=re.I)
    if len(sections) < 3:
        raise ValueError("Missing FFmpeg security releases")
    for new, body in zip(sections[1::2], sections[2::2]):
        cves = sorted(set(re.findall(r"CVE-\d{4}-\d+", body.split("<h2>")[0])))
        if number(new) > number(version) and cves:
            yield f'ffmpeg {version}: {new} fixes {", ".join(cves)}. {FFMPEG}'


def releases(name, pin, records):
    for row in records:
        if row["draft"] or row["prerelease"] or number(row["tag_name"]) <= number(pin):
            continue
        reason = SECURITY.search((row["name"] or "") + "\n" + (row["body"] or ""))
        if reason:
            yield f'{name} {pin}: review {row["tag_name"]} release notes ({reason[0]}). {row["html_url"]}'


def crates():
    packages = set()
    for folder in [ROOT, ROOT / "text", ROOT / "recorder"]:
        for p in tomllib.loads((folder / "Cargo.lock").read_text())["package"]:
            if "checksum" in p:
                packages.add((p["name"], p["version"]))
    queries = [{"package": {"ecosystem": "crates.io", "name": n}, "version": v} for n, v in sorted(packages)]
    while queries:
        results = json.loads(fetch("https://api.osv.dev/v1/querybatch", {"queries": queries}))["results"]
        more = []
        for query, entry in zip(queries, results, strict=True):
            if "next_page_token" in entry:
                more.append(dict(query, page_token=entry["next_page_token"]))
            for advisory in entry.get("vulns", []):
                key = advisory["id"]
                record = json.loads(fetch("https://api.osv.dev/v1/vulns/" + key))
                if record.get("withdrawn"):
                    continue
                fixes = {event["fixed"] for item in record["affected"] if item["package"]["name"] == query["package"]["name"]
                         for span in item.get("ranges", []) if span["type"] == "SEMVER"
                         for event in span["events"] if "fixed" in event and number(event["fixed"]) > number(query["version"])}
                fixed = ", ".join(sorted(fixes, key=number)) or "no newer fix listed"
                yield f'{query["package"]["name"]} {query["version"]}: {key}, {fixed}. https://osv.dev/vulnerability/{key}'
        queries = more


def main():
    alerts, errors = [], []

    def check(label, read):
        try:
            alerts.extend(read())
        except (ValueError, KeyError, OSError, subprocess.SubprocessError, TypeError):
            errors.append(f"Could not check {label}. Inspect the feed and rerun.")

    check("Debian", lambda: tracker(json.loads(fetch(TRACKER + "/data/json")), LIBS))
    check("FFmpeg", lambda: ffmpeg(fetch(FFMPEG), LIBS["ffmpeg"]["version"]))
    for name, item in LIBS.items():
        if "github" in item:
            url = "https://api.github.com/repos/" + item["github"] + "/releases?per_page=100"
            check(name, lambda: releases(name, item["version"], json.loads(fetch(url))))
    check("OSV", crates)
    lines = [f"Checked {len(LIBS)} pinned sources and three Cargo lockfiles.",
             *sorted(set(alerts)), *errors]
    report = "\n".join(lines) + "\n"
    print(report)
    if path := os.getenv("GITHUB_STEP_SUMMARY"):
        with Path(path).open("a") as stream:
            stream.write(report.replace("\n", "\n\n"))
    return int(bool(errors or alerts))


if __name__ == "__main__":
    raise SystemExit(main())
