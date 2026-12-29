#!/usr/bin/env python3
"""Run one GNOME screenshot consent case inside a fresh offline Bubblewrap lab."""

import argparse
import json
import os
from pathlib import Path
import re
import struct
import subprocess as sp
import tempfile
import time

from desktops import run as displays


def private_session(lunar):
    # Never inherit a desktop, a11y bridge, bus, home or network from the caller.
    ephemeral = {line.split()[4] for line in Path("/proc/self/mountinfo").read_text().splitlines()
                 if " - tmpfs " in line}
    if (not {"/tmp", "/run"} <= ephemeral or Path("/proc/1/comm").read_text().strip() != "bwrap"
            or set(re.findall(r"^\s*([^\s:]+):", Path("/proc/net/dev").read_text(), re.M)) != {"lo"}
            or any(key in os.environ for key in ("DISPLAY", "WAYLAND_DISPLAY", "AT_SPI_BUS_ADDRESS",
                                                  "DBUS_SESSION_BUS_ADDRESS", "DBUS_SYSTEM_BUS_ADDRESS"))
            or Path("/run/dbus/system_bus_socket").exists()):
        raise RuntimeError("expected a new offline Bubblewrap PID namespace without a desktop")
    home = tempfile.mkdtemp(prefix="lunar-gnome-", dir="/tmp")
    os.chdir(home)
    user = os.environ["USER"]
    os.environ.clear()
    apps = Path(home) / ".local/share/applications"
    apps.mkdir(parents=True)
    src = Path(__file__).resolve().parents[1]
    (apps / "org.lunarsolar.Lunar.desktop").symlink_to(src / "assets/org.lunarsolar.Lunar.desktop")
    template = (src / "capture/org.lunarsolar.Solar.Capture.desktop.in").read_text()
    program = str(lunar.with_name("solar-capture"))
    (apps / "org.lunarsolar.Solar.Capture.desktop").write_text(template.replace("@capture_program@", program))
    os.environ.update(PATH=f"{lunar.parent}:/usr/bin", USER=user, HOME=home, LANG="C.UTF-8",
                      XDG_RUNTIME_DIR=home,
                      XDG_SESSION_TYPE="wayland", XDG_CURRENT_DESKTOP="GNOME", LP_NUM_THREADS="2",
                      GSETTINGS_BACKEND="keyfile", ATSPI_DBUS_IMPLEMENTATION="dbus-daemon",
                      QT_LINUX_ACCESSIBILITY_ALWAYS_ON="1", QT_FORCE_STDERR_LOGGING="1")
    for kind in ("SYSTEM", "SESSION"):
        address = sp.check_output(["dbus-daemon", "--session", "--fork", "--nopidfile",
                                   "--print-address=1"], text=True, timeout=5)
        os.environ[f"DBUS_{kind}_BUS_ADDRESS"] = address.strip()


def descendants(node):
    yield node
    for index in range(node.get_child_count()):
        yield from descendants(node.get_child_at_index(index))


def test(case, binary):
    import dbus
    import gi
    gi.require_version("Atspi", "2.0")
    from gi.repository import Atspi, GLib

    sp.run(["gsettings", "set", "org.gnome.desktop.interface", "toolkit-accessibility", "true"],
           timeout=5, check=True)
    (shell,), _ = displays.screen("gnome")
    sp.run(["dbus-update-activation-environment", "WAYLAND_DISPLAY"], timeout=5, check=True)
    sp.Popen(["pipewire"])
    Atspi.init()
    image, _ = displays.fixtures()
    time.sleep(2)
    viewer = sp.Popen([binary, "open", image])

    def wait_for(proc, match):
        deadline = time.monotonic() + 16
        while time.monotonic() < deadline:
            displays.running(proc)
            while GLib.MainContext.default().iteration(False):
                pass
            desktop = Atspi.get_desktop(0)
            try:
                for index in range(desktop.get_child_count()):
                    app = desktop.get_child_at_index(index)
                    if app.get_process_id() != proc.pid:
                        continue
                    for node in descendants(app):
                        if node.get_state_set().contains(Atspi.StateType.SHOWING) and match(node):
                            return node
            except GLib.Error as error:
                # Shell can destroy an accessible between listing its parent and reading its state.
                if (error.domain != "atspi_error"
                        or "does not exist" not in error.message):
                    raise
                desktop.clear_cache()
            time.sleep(.12)
        raise TimeoutError(f"missing test surface for {proc.args[0]}")

    wait_for(viewer, lambda node: node.get_name().startswith(image.name))
    bus = dbus.SessionBus()
    info = dbus.Interface(bus.get_object("org.freedesktop.DBus", "/org/freedesktop/DBus"),
                          "org.freedesktop.DBus")
    service = "org.gnome.Mutter.RemoteDesktop"
    for name in (service, "org.gnome.Shell"):
        if info.GetConnectionUnixProcessID(name) != shell.pid:
            raise RuntimeError(f"{name} must be the headless process this test started")
    mutter = dbus.Interface(bus.get_object(service, "/org/gnome/Mutter/RemoteDesktop"), service)
    keys = dbus.Interface(bus.get_object(service, mutter.CreateSession()), service + ".Session")
    keys.Start()

    def press(symbol):
        keys.NotifyKeyboardKeysym(symbol, True)
        keys.NotifyKeyboardKeysym(symbol, False)

    def consent(label):
        def focused_choice(node):
            if node.get_role() != Atspi.Role.DIALOG:
                return False
            items = {n.get_name(): n for n in descendants(node)
                     if n.get_state_set().contains(Atspi.StateType.SHOWING)}
            if not {"Allow Solar Capture to Take Screenshots?", "Allow", "Deny"} <= items.keys():
                return False
            button = items[label]
            button.clear_cache()
            return (button.get_role() == Atspi.Role.PUSH_BUTTON
                    and button.get_state_set().contains(Atspi.StateType.FOCUSED))
        wait_for(shell, focused_choice)

    escape, tab, enter = 0xff1b, 0xff09, 0xff0d
    output = Path.cwd() / "requested.png"
    trace = Path("request.log")
    try:
        time.sleep(.5)
        press(escape)  # Leave GNOME's initial Activities overview.
        time.sleep(.8)
        displays.running(viewer)
        with trace.open("wb") as log:
            observer = sp.Popen(["dbus-monitor", "--session", "interface='org.freedesktop.portal.Request'",
                                 "interface='org.freedesktop.impl.portal.Screenshot'",
                                 "interface='org.freedesktop.impl.portal.Access',destination='org.gnome.Shell'"],
                                stdout=log)
        command = [binary, "capture", "--backend", "portal", "--no-copy", "--no-notify"]
        setup = sp.Popen([*command, "--setup"], stdout=sp.PIPE, text=True)
        wait_for(setup, lambda node: node.get_role() == Atspi.Role.PUSH_BUTTON
                 and node.get_name() == "Request access"
                 and node.get_state_set().contains(Atspi.StateType.FOCUSED))
        approved = case in ("allow", "region")
        if case == "cancel":
            press(escape)
        else:
            press(enter)
            consent("Deny")
            if approved:
                press(tab)
                consent("Allow")
            press(escape if case == "escape" else enter)
        receipt, _ = setup.communicate(timeout=12)
        expected = {"allow": 0, "region": 0, "cancel": 130, "deny": 1, "escape": 1}
        if setup.returncode != expected[case]:
            raise RuntimeError(f"unexpected setup exit: {setup.returncode}")
        result = {"case": case, "setup_exit": setup.returncode}
        stdout = ""
        if approved:
            test_file = Path(receipt.strip())
            if (not test_file.is_file() or test_file == image or not displays.visible(test_file)
                    or set(Path.cwd().glob("*.png")) != {image, test_file}
                    or test_file.as_uri() not in trace.read_text()):
                raise ValueError("setup must print the actual portal image of the fixture")
            command.extend(["--output", output])
            if case == "region":
                command.append("--region")
            displays.running(viewer)
            capture = sp.Popen(command, stdout=sp.PIPE, text=True)
            if case == "region":
                wait_for(capture, lambda n: n.get_name() == "Solar Selection"
                         and n.get_state_set().contains(Atspi.StateType.FOCUSED))
                press(escape)
            stdout, _ = capture.communicate(timeout=12)
            if capture.returncode != (0 if case == "allow" else 130):
                raise RuntimeError(f"unexpected capture exit: {capture.returncode}")
            result["capture_exit"] = capture.returncode
        elif receipt.strip() or set(Path.cwd().glob("*.png")) != {image}:
            raise ValueError("unexpected image after denial")
        displays.running(observer)
        observer.terminate()
        observer.wait(timeout=3)
    finally:
        keys.Stop()

    text = trace.read_text()
    pattern = r"/lunar_\w+; interface=org.freedesktop.portal.Request; member=Response\s+uint32 (\d+)"
    status = [int(value) for value in re.findall(pattern, text)]
    backend = info.GetNameOwner("org.freedesktop.impl.portal.desktop.gnome")
    calls = [line for line in text.splitlines() if "member=Screenshot" in line]
    prompts = 0 if case == "cancel" else 1
    expected_responses = [0, 0] if approved else [2] * prompts
    if (status != expected_responses or len(calls) != (2 if approved else 0)
            or any(f"destination={backend} " not in line for line in calls)
            or text.count("member=AccessDialog") != prompts
            or (prompts and 'string "org.lunarsolar.Solar.Capture"' not in text)):
        raise RuntimeError(f"unexpected portal trace: {text}")
    result["portal"] = status
    if case == "allow":
        size = struct.unpack(">II", output.read_bytes()[16:24])
        if (stdout.strip() != str(output) or size != (1280, 800) or output.stat().st_mode & 0o077
                or not displays.visible(output)):
            raise ValueError("expected an owner-private screenshot of the two-color fixture")
        result.update(pixels="red+teal", size=size)
    elif output.exists() or stdout.strip():
        raise ValueError("unexpected export after denial or cancellation")
    print(json.dumps(result), flush=True)


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("case", choices=["allow", "deny", "escape", "region", "cancel"])
    parser.add_argument("--bin", type=Path, default=Path(__file__).resolve().parents[1] / "build/bin")
    args = parser.parse_args()
    lunar = args.bin.resolve() / "lunar"
    private_session(lunar)
    test(args.case, lunar)
