"""Additional synthetic screen labels, separate from the training text."""
import argparse
import os
from pathlib import Path
import subprocess
import tempfile

from smoke import edit_distance, fixture

FONTS = ("DejaVu Sans Condensed", "Liberation Mono", "Adwaita Mono")
LABELS = {
    "English": [
        "Open the first item in this list.",
        "Reset the game controller",
        "Monday at 10:30 PM",
        "Upload a larger profile picture",
        "Store files only on this device",
        "The hotel has a swimming pool.",
        "Can I use my old account?",
        "Your next bus arrives in 25 min",
        "Show the latest security alerts",
        "I have just read your report.",
        "Where is the closest station?",
        "Create a group chat",
        "Keep the window above other apps",
        "Unusual activity on your account",
        "Save a local copy of the movie",
        "The studio lights went out.",
    ],
    "Mixed": [
        "Đặt tên cho bộ sưu tập",
        "File / Trình đơn",
        "Lưu ảnh vào máy tính",
        "Thư mục mới Ctrl+Shift+N",
        "Mở Lunar từ màn hình chính",
        "Không có kết nối Internet",
        "Thông tin hiển thị trên màn hình",
        "Screen 3 of 8",
        "Brightness 65%",
        "Trang chủ và đường dẫn",
        "Dừng phát trên thiết bị này",
        "Tìm kiếm tập tin",
        "Nhiệt độ màu 5500K",
        "Gửi tới địa chỉ mới",
        "Ứng dụng mặc định",
        "Lunar Settings",
    ],
}


def evaluate(binary, path):
    for font in FONTS:
        matched = subprocess.check_output(["fc-match", "-f", "%{family}", font], text=True)
        if font not in matched.split(","):
            raise RuntimeError(f"Missing font: {font}")
    for name, group in LABELS.items():
        edits = total = exact = lines = 0
        sample = "\n".join(group)
        for size in (14, 18):
            for font in FONTS:
                fixture(path, group, size, dark=size == 14, font=font)
                result = subprocess.check_output([binary, path], timeout=30).decode().strip()
                edits += edit_distance(sample, result)
                total += len(sample)
                exact += sum(x == y for x, y in zip(group, result.splitlines()))
                lines += len(group)
        print(f"{name}: {edits}/{total} edits ({edits/total:.2%}), {exact}/{lines} exact lines")


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("binary", type=Path)
    args = parser.parse_args()
    with tempfile.TemporaryDirectory(prefix="lunar-screens-") as tmp:
        os.environ["XDG_DATA_HOME"] = tmp
        evaluate(args.binary, Path(tmp) / "screen.png")
