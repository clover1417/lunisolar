#!/usr/bin/env python3
"""Local-only streaming checks using a generated silent test pattern."""
from http.server import BaseHTTPRequestHandler, ThreadingHTTPServer
from pathlib import Path
import json
import os
import re
import subprocess as sp
import sys
import tempfile
import threading

BIN = Path(sys.argv[1] if len(sys.argv) > 1 else "build/bin").resolve()


class Fixture(BaseHTTPRequestHandler):
    def log_message(self, *args):
        pass

    def do_GET(self):
        if self.path not in self.server.allowed:
            self.send_error(404)
            return
        path = self.server.allowed[self.path]
        total = path.stat().st_size
        header = self.headers.get("Range", "")
        chunk = re.fullmatch(r"bytes=(\d+)-(\d*)", header)
        self.server.requests.append((self.path, header))
        start = int(chunk[1]) if chunk else 0
        end = min(total-1, int(chunk[2])) if chunk and chunk[2] else total-1
        if end < start:
            self.send_error(416)
            return
        self.send_response(206 if chunk else 200)
        self.send_header("Content-Type", {
            ".m3u8": "application/vnd.apple.mpegurl", ".ts": "video/mp2t", ".mkv": "video/x-matroska",
        }[path.suffix])
        self.send_header("Accept-Ranges", "bytes")
        self.send_header("Content-Length", str(end - start + 1))
        if chunk:
            self.send_header("Content-Range", f"bytes {start}-{end}/{total}")
        self.end_headers()
        try:
            with path.open("rb") as f:
                f.seek(start)
                self.wfile.write(f.read(end - start + 1))
        except (ConnectionResetError, BrokenPipeError):
            pass


def cmd(*args):
    return sp.check_output(args, timeout=30)


def ff(*args):
    return cmd("ffmpeg", "-v", "error", "-nostdin", "-filter_threads", "1", *args)


def smoke(url, file, options):
    env = dict(os.environ, LUNAR_SESSION=json.dumps({"options": dict(options, hwdec="no")}))
    result = sp.run([BIN / "lunar-gui", "--smoke", "--snapshot", file, url],
                    env=env, capture_output=True, timeout=24)
    assert result.returncode == 0 and b"ready_ms" in result.stdout, result
    assert b"qrc:/" not in result.stderr, result.stderr
    data = ff("-i", file, "-vf", "scale=20:20", "-frames:v", "1", "-pix_fmt", "rgb24", "-f", "rawvideo", "-")
    assert len(data) == 1200 and len(set(data[420:780])) >= 16
    print(url.split("/")[-1], result.stdout.decode().strip())


def suite():
    ff("-f", "lavfi", "-i", "testsrc2=size=320x180:rate=20", "-t", "6", "-threads", "1",
       "-g", "20", "-c:v", "ffv1", "movie.mkv")
    ff("-i", "movie.mkv", "-c:v", "mpeg2video", "-threads", "1", "-g", "10", "-f", "hls",
       "-hls_time", "1", "-hls_list_size", "0", "index.m3u8")
    with ThreadingHTTPServer(("127.0.0.1", 0), Fixture) as http:
        http.requests = []
        http.allowed = {"/"+p.name: p for p in Path.cwd().iterdir() if p.suffix in {".mkv", ".ts", ".m3u8"}}
        url = "http://127.0.0.1:" + str(http.server_port)
        thread = threading.Thread(target=http.serve_forever, daemon=True)
        thread.start()
        try:
            smoke(url + "/movie.mkv", "movie.png", {"start":"3.2", "speed":"1.5", "pause":"yes"})
            assert any(header for path,header in http.requests if path == "/movie.mkv")
            smoke(url + "/index.m3u8", "hls.png", {"hls-bitrate":"500000", "length":"2"})
            assert any(path.endswith(".ts") for path,_ in http.requests)
            info = json.loads(cmd(BIN/"lunar", "info", url+"/movie.mkv", "--json"))
            assert info["streams"][0]["width"] == 320
            cmd(BIN/"lunar", "modules", "disable", "streaming")
            before = len(http.requests)
            rejected = sp.run([BIN/"lunar", "play", url+"/movie.mkv"], capture_output=True, timeout=5)
            assert rejected.returncode == 1 and b"streaming disabled" in rejected.stderr
            assert len(http.requests) == before
            print("Passed HTTP Range, HLS segments, ffprobe and disabled-stream guard")
        finally:
            http.shutdown()
            thread.join()


with tempfile.TemporaryDirectory(prefix="lunar-streams-") as root:
    os.chdir(root)
    os.environ.update(HOME=root, XDG_CACHE_HOME=root, XDG_RUNTIME_DIR=root,
                      XDG_CONFIG_HOME=root, QT_QPA_PLATFORM="offscreen", QT_IM_MODULE="compose",
                      QT_QPA_PLATFORMTHEME="basic", LUNAR_SOLAR_CONFIG=root+"/lunar.toml",
                      DBUS_SESSION_BUS_ADDRESS="unix:path=/dev/null", QT_FORCE_STDERR_LOGGING="1",
                      no_proxy="127.0.0.1", NO_PROXY="127.0.0.1")
    suite()
