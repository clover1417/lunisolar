"""Split one Debian 12 staging tree into native packages and a relocatable tree."""
import os
from pathlib import Path
import platform
import re
import shutil
import subprocess as sp
import sys
import tarfile
import tempfile
import time
import tomllib

from sources import ROOT, SITE, VERSION

APP = "lunar-solar"
LICENSE = tomllib.loads((ROOT / "Cargo.toml").read_text())["package"].get("license", "")
ARCHES = {"x86_64": "amd64", "aarch64": "arm64", "any": "all"}
REL = 8
DATA = "lunar-ocr-data"
PACKAGES = {
    APP: ("Shared command dispatcher and settings for Lunar and Solar", None),
    "lunar-media": ("Lunar command line, terminal browser and export", APP),
    "lunar-gui": ("Lunar image viewer and editor", "lunar-media"),
    "lunar-playback": ("Video and audio playback in Lunar", "lunar-gui"),
    "solar": ("Solar screenshots, selection and color picker", APP),
    "solar-record": ("Screen, camera and audio recording for Solar", "solar"),
    "lunar-text": ("Text recognition and document reader", None),
    DATA: ("Lunar recognition model for Latin, Greek and Cyrillic text", None),
}
TEXT_TOOLS = {
    "lunar-text": "text extraction",
    DATA: "recognize text in images and scanned documents",
}
RECOMMENDS = {
    "lunar-media": {
        "lunar-gui": "native image viewer and annotation tools",
        "lunar-playback": "graphical video and audio player",
        **TEXT_TOOLS,
    },
    "solar": {
        "solar-record": "video, sound, camera and replay",
        **TEXT_TOOLS,
    },
}
QT = ["libqt6core6t64 (>= 6.4) | libqt6core6 (>= 6.4)", "libqt6gui6t64 | libqt6gui6",
      "libqt6widgets6t64 | libqt6widgets6", "libqt6network6t64 | libqt6network6",
      "libqt6concurrent6t64 | libqt6concurrent6", "qt6-qpa-plugins", "qt6-wayland",
      "qt6-svg-plugins | libqt6svg6 (<< 6.5)", "libqt6svg6", "libzbar0t64 | libzbar0", "libgl1"]
QML = ["qml6-module-" + name for name in (
    "qtcore qt-labs-folderlistmodel qtqml-workerscript qtqml-models qtquick qtquick-controls "
    "qtquick-dialogs qtquick-layouts qtquick-window qtquick-templates qtquick-shapes").split()]
DEB = {
    "lunar-media": ["ffmpeg", "mpv"],
    "lunar-gui": QT + QML + ["libqt6qml6", "libqt6quick6", "libqt6quickcontrols2-6", "qt6-image-formats-plugins"],
    "lunar-playback": ["libmpv2", "libqt6opengl6t64 | libqt6opengl6"],
    "solar": QT + ["libqt6dbus6t64 | libqt6dbus6", "libwayland-client0", "libxcb1", "libxcb-keysyms1",
                   "libxcb-xfixes0", "wl-clipboard"],
    "solar-record": ["libpipewire-0.3-0t64 | libpipewire-0.3-0 (>= 0.3.64)", "libpulse0", "libdrm2",
                     "libva2", "libva-drm2", "libvulkan1", "libopus0", "libxcb-shm0", "libxcb-shape0", "ffmpeg"],
    "lunar-text": ["libgif7", "libtiff6", "libwebp7", "libwebpmux3", "libopenjp2-7", "zlib1g",
                   "libpng16-16t64 | libpng16-16", "poppler-utils", "ffmpeg"],
}
RPM_QT = ["(qt6-qtwayland or qt6-wayland-integration)", "libQt6Svg.so.6()(64bit)", "libzbar.so.0()(64bit)"]
RPM = {
    "lunar-media": ["mpv", "/usr/bin/ffmpeg", "/usr/bin/ffprobe"],
    "lunar-gui": RPM_QT + ["(qt6-qtdeclarative or qt6-declarative-imports)", "(qt6-qtimageformats or qt6-imageformats)"],
    "solar": RPM_QT + ["wl-clipboard"],
    "solar-record": ["/usr/bin/ffmpeg", "/usr/bin/ffprobe", "libvulkan.so.1()(64bit)"],
    "lunar-text": ["/usr/bin/ffmpeg", "/usr/bin/ffprobe", "/usr/bin/pdftotext", "/usr/bin/pdftoppm"],
}
ARCH_QT = "qt6-base>=6.4 qt6-wayland qt6-svg zbar libglvnd"
ARCH = {
    "lunar-media": "mpv ffmpeg",
    "lunar-gui": ARCH_QT + " qt6-declarative qt6-imageformats",
    "lunar-playback": "mpv",
    "solar": ARCH_QT + " wayland libxcb xcb-util-keysyms wl-clipboard",
    "solar-record": "libpulse libpipewire libdrm libva opus vulkan-icd-loader ffmpeg",
    "lunar-text": "libpng libtiff libwebp giflib openjpeg2 zlib poppler ffmpeg",
}
PRIVATE = {
    "lunar-text": "tesseract leptonica jpeg",
    "solar-record": "avcodec avdevice avfilter avformat avutil swresample swscale x264 x265 openh264 SvtAv1Enc placebo",
}


def filenames(name, arch):
    return (f"{name}_{VERSION}-1_{ARCHES[arch]}.deb",
            f"{name}-{VERSION}-1.{'noarch' if arch == 'any' else arch}.rpm",
            f"{name}-{VERSION}-{REL}-{arch}.pkg.tar.zst")


def portable_name(arch):
    return f"{APP}-{VERSION}-linux-{arch}.tar.gz"


def run(*cmd, **kwargs):
    sp.run(cmd, check=True, timeout=180, **kwargs)


def output(*cmd):
    return sp.check_output(cmd, text=True, timeout=30).strip()


def files(root):
    return sorted(f for f in root.rglob("*") if f.is_file() or f.is_symlink())


def elfs(root):
    for path in files(root):
        if not path.is_symlink():
            with path.open("rb") as f:
                if f.read(4) == b"\x7fELF":
                    yield path


def install_private(prefix, sdk):
    for file in elfs(prefix):
        run("strip", "--strip-unneeded", file)
    for worker, names in PRIVATE.items():
        target = prefix / "lib" / APP / worker
        target.mkdir(parents=True)
        run("patchelf", "--set-rpath", f"$ORIGIN/../lib/{APP}/{worker}", prefix / "bin" / worker)
        for name in names.split():
            lib = (sdk / f"lib/lib{name}.so").resolve(strict=True)
            soname = output("patchelf", "--print-soname", lib)
            if not lib.is_relative_to(sdk) or not re.fullmatch(r"lib[\w.-]+\.so\.[\d.]+", soname):
                raise ValueError(f"Unexpected library: {lib} ({soname})")
            dest = target / soname
            shutil.copyfile(lib, dest)
            run("strip", "--strip-unneeded", dest)
            run("patchelf", "--set-rpath", "$ORIGIN", dest)
    # Fedora and openSUSE can ship an ABI-compatible stub that cannot decode
    # Solar's H.264 recordings. Bind the real library locally before libmpv.
    plugin = prefix / "lib/lunar/liblunar-video.so"
    codec, = (prefix / "lib" / APP / "solar-record").glob("libopenh264.so.*")
    shutil.copyfile(codec, plugin.parent / codec.name)
    run("patchelf", "--add-needed", codec.name, plugin)
    run("patchelf", "--set-rpath", "$ORIGIN", plugin)


def audit(prefix, arch):
    for file in elfs(prefix):
        with file.open("rb") as stream:
            machine = int.from_bytes(stream.read(20)[18:], "little")
        if machine != {"x86_64": 62, "aarch64": 183}[arch]:
            raise ValueError(f"Wrong processor: {file}")
        symbols = output("readelf", "--version-info", file)
        versions = re.findall(r"\bGLIBC_(\d+)\.(\d+)", symbols)
        if ("Qt_6_PRIVATE_API" in symbols or re.search(r"Qt_6\.(?:[5-9]|\d{2})\b", symbols)
                or any((int(a), int(b)) > (2, 36) for a, b in versions)):
            raise ValueError(f"Outside Debian 12 public ABI: {file}")
        links = output("ldd", "-r", file)
        if "not found" in links or "undefined symbol" in links:
            raise ValueError(f"{file}: {links}")
        if file.name in PRIVATE or file.name == "liblunar-video.so":
            deps = (list(file.parent.glob("libopenh264.so.*")) if file.name == "liblunar-video.so"
                    else files(prefix / "lib" / APP / file.name))
            for dep in deps:
                if f"=> {dep}" not in links and not any(
                    Path(link).resolve() == dep for link in re.findall(r"=> (/\S+) ", links)
                ):
                    raise ValueError(f"{file.name} did not load {dep} privately")
        print("ABI checked:", file.relative_to(prefix))


def owner(path):
    name = path.name
    if path.parent.name == "models":
        return DATA
    if path.parts[0] == "lib":
        return "lunar-playback" if path.parts[1] == "lunar" else path.parts[2]
    if path.parts[0:2] == ("share", "licenses"):
        return path.parts[2]
    if name in (APP, "lunar-text", "lunar-gui", "solar-record"):
        return name
    if name == "org.lunarsolar.Lunar.desktop":
        return "lunar-gui"
    if name.endswith((".Voice.desktop", ".Camera.desktop")):
        return "solar-record"
    if "Solar" in name or name.lstrip("_").startswith("solar"):
        return "solar"
    if "Lunar" in name or name.lstrip("_").startswith("lunar"):
        return "lunar-media"
    raise ValueError(f"Unassigned file: {path}")


def deb(stage, dest, name, arch, size):
    desc, parent = PACKAGES[name]
    deps = [] if name == DATA else ["libc6 (>= 2.36)", "libgcc-s1", "libstdc++6"]
    if parent:
        deps.append(f"{parent} (= {VERSION}-1)")
    deps += DEB.get(name, [])
    fields = [f"Package: {name}", f"Version: {VERSION}-1", f"Architecture: {ARCHES[arch]}",
              "Section: multimedia", "Priority: optional", f"Installed-Size: {(size + 1023)//1024}",
              "Maintainer: Lunar and Solar <205713029+clover1417@users.noreply.github.com>",
              f"Homepage: {SITE}", f"Description: {desc}"]
    if deps:
        fields.append("Depends: " + ", ".join(deps))
    if name == "lunar-media":
        fields += ["Conflicts: lunar", "Suggests: yt-dlp"]
    recommends = list(RECOMMENDS.get(name, ()))
    if name == "solar":
        recommends.append("liblayershellqtinterface6")
    if recommends:
        fields.append("Recommends: " + ", ".join(recommends))
    if LICENSE and name != DATA:
        target = stage / "usr/share/doc" / name / "copyright"
        target.parent.mkdir(parents=True, exist_ok=True)
        shutil.copyfile(ROOT / "LICENSE", target)
    (stage / "DEBIAN").mkdir()
    (stage / "DEBIAN/control").write_text("\n".join(fields) + "\n")
    run("dpkg-deb", "--root-owner-group", "--threads-max=2", "-Zxz", "--build", stage, dest)


def rpm(stage, dest, name, arch, license):
    desc, parent = PACKAGES[name]
    deps = list(RPM.get(name, []))
    if parent:
        deps.append(f"{parent} = {VERSION}-1")
    # Both distributions expose ELF sonames. Never advertise our private copies
    # as providers or let the solver satisfy a private edge from the host.
    private = {p.name for p in files(stage / "usr/lib")}
    needed = set()
    for binary in elfs(stage / "usr"):
        needed.update(output("patchelf", "--print-needed", binary).splitlines())
    for soname in sorted(needed - private):
        deps.append(f"{soname}()(64bit)")
    if needed:
        deps.append("glibc >= 2.36")
    requires = "".join(f"Requires: {dep}\n" for dep in deps)
    requires += "".join(f"Recommends: {dep}\n" for dep in RECOMMENDS.get(name, ()))
    if name == "solar":
        requires += "Recommends: libLayerShellQtInterface.so.6()(64bit)\n"
    paths = []
    for p in sorted((stage / "usr").rglob("*")):
        if p.is_dir():
            if p.name in PACKAGES or p.name in ("lunar", "models"):
                paths.append("%dir /" + str(p.relative_to(stage)))
        else:
            paths.append("/" + str(p.relative_to(stage)))
    spec = stage / "package.spec"
    spec.write_text(f"""%global _build_id_links none
%global _buildhost lunar-solar
%global _rpmformat 4
%global __spec_install_post %{{nil}}
%global _binary_payload w6T2.xzdio
Name: {name}
Version: {VERSION}
Release: 1
Summary: {desc}
License: {license or 'NOASSERTION'}
URL: {SITE}
BuildArch: {'noarch' if arch == 'any' else arch}
AutoReqProv: no
{requires}
%description
{desc}

%install
mkdir -p "%{{buildroot}}"
cp -a "{stage}/usr" "%{{buildroot}}/"

%files
%defattr(-,root,root,-)
""" + "\n".join(paths) + "\n")
    run("rpmbuild", "--define", f"_topdir {stage}/rpmbuild", "--define", "_smp_build_ncpus 2",
        "--quiet", "-bb", spec)
    package, = (stage / "rpmbuild/RPMS").glob("*/*.rpm")
    if package.name != dest.name:
        raise ValueError(package.name)
    shutil.move(package, dest)


def pacman(stage, dest, name, arch, license, size):
    desc, parent = PACKAGES[name]
    deps = [] if name == DATA else ["glibc>=2.36", "gcc-libs"]
    if parent:
        deps.append(f"{parent}={VERSION}-{REL}")
    deps += ARCH.get(name, "").split()
    lines = [f"pkgname = {name}", f"pkgbase = {APP}", f"pkgver = {VERSION}-{REL}", f"pkgdesc = {desc}",
             f"url = {SITE}", f"builddate = {int(time.time())}", "packager = Lunar and Solar",
             f"size = {size}", f"arch = {arch}"]
    if license:
        lines.append("license = " + license)
    lines += ["depend = " + dep for dep in deps]
    lines += [f"optdepend = {dep}: {reason}" for dep, reason in RECOMMENDS.get(name, {}).items()]
    if name == "lunar-media":
        lines += [f"provides = lunar={VERSION}-{REL}", "conflict = lunar", "replaces = lunar",
                  "optdepend = yt-dlp: play web videos"]
    if name == "solar":
        lines.append("optdepend = layer-shell-qt: position Wayland overlays")
    (stage / ".PKGINFO").write_text("\n".join(lines) + "\n")
    entries = ["--uid", "0", "--gid", "0", "--uname", "root", "--gname", "root", ".PKGINFO", "usr"]
    run("bsdtar", "-czf", ".MTREE", "--format=mtree",
        "--options=!all,use-set,type,uid,gid,mode,time,size,sha256", *entries, cwd=stage)
    run("bsdtar", "--zstd", "-cf", dest, *entries, ".MTREE", cwd=stage)


def portable(prefix, dest):
    with tarfile.open(dest, "w:gz") as tar:
        tar.add(prefix / "bin" / APP, arcname=APP)
        for path in files(prefix):
            tar.add(path, arcname=str(path.relative_to(prefix)))
        for app in ("lunar", "solar"):
            info = tarfile.TarInfo(app)
            info.type, info.linkname, info.mode = tarfile.SYMTYPE, "bin/" + app, 0o755
            tar.addfile(info)
        data = b"\n".join(p.read_bytes() for p in sorted(prefix.glob("share/licenses/*/THIRD-PARTY.txt")))
        import io
        info = tarfile.TarInfo("THIRD-PARTY.txt")
        info.size = len(data)
        tar.addfile(info, io.BytesIO(data))


def package(prefix, sdk, inventory, out):
    arch = platform.machine()
    out.mkdir(parents=True)
    install_private(prefix, sdk)
    audit(prefix, arch)
    run("python3", ROOT / "tests/paths.py", prefix, ROOT, prefix.parent, sdk)
    for path in inventory.glob("*.txt"):
        target = prefix / "share/licenses" / path.stem / "THIRD-PARTY.txt"
        target.parent.mkdir(exist_ok=True, parents=True)
        shutil.copyfile(path, target)
    if LICENSE:
        for name in PACKAGES.keys() - {DATA}:
            target = prefix / "share/licenses" / name / "LICENSE"
            target.parent.mkdir(exist_ok=True, parents=True)
            shutil.copyfile(ROOT / "LICENSE", target)
    # Receipts belong only to source installs. A native package manager owns its own files.
    for receipt in prefix.glob("share/*/.lunar-solar-files"):
        receipt.unlink()
    portable(prefix, out / portable_name(arch))
    native_packages(prefix, out, arch)


def native_packages(prefix, out, arch):
    for name in PACKAGES:
        cpu = "any" if name == DATA else arch
        if name == DATA and arch != "x86_64":
            continue
        license = "Apache-2.0" if name == DATA else LICENSE
        with tempfile.TemporaryDirectory(dir=out.parent) as tmp:
            stage = Path(tmp)
            size = 0
            for path in files(prefix):
                rel = path.relative_to(prefix)
                if owner(rel) == name:
                    target = stage / "usr" / rel
                    target.parent.mkdir(parents=True, exist_ok=True)
                    shutil.copy(path, target, follow_symlinks=False)
                    size += path.lstat().st_size
            if not size:
                raise ValueError(f"Empty package: {name}")
            d, r, p = [out / f for f in filenames(name, cpu)]
            rpm(stage, r, name, cpu, license)
            pacman(stage, p, name, cpu, license, size)
            (stage / ".MTREE").unlink()
            (stage / ".PKGINFO").unlink()
            (stage / "package.spec").unlink()
            shutil.rmtree(stage / "rpmbuild")
            deb(stage, d, name, cpu, size)


if __name__ == "__main__":
    package(*(Path(p).resolve() for p in sys.argv[1:]))
