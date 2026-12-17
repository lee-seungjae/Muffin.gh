"""Exercise the actual portable app on a disposable Windows desktop."""
import base64
import ctypes
import re
import subprocess
import sys
import time
from html.parser import HTMLParser
from pathlib import Path

out = Path("evidence").resolve()
out.mkdir(exist_ok=True)
path = out / "한글 테스트.md"
exe = Path("app/Muffin.exe").resolve()
expected = ["첫 문단", "두 번째", "", "세 번째", "", "", "마지막\n다음 줄\n\n끝"]


class Paragraphs(HTMLParser):
    def __init__(self):
        super().__init__()
        self.items = []

    def handle_starttag(self, name, attrs):
        if name == "p":
            self.items.append("")
        elif name == "br":
            self.items[-1] += "\n"

    def handle_data(self, data):
        if self.items:
            self.items[-1] += data.replace("\n", "").replace("\xa0", "")


if "--html" in sys.argv:
    parser = Paragraphs()
    parser.feed((out / "rendered.html").read_text(encoding="utf-8-sig"))
    print("GFM paragraphs:", repr(parser.items))
    assert parser.items == expected
    sys.exit(0)

import win32gui
import win32ui
import win32process
from PIL import Image
from pywinauto.keyboard import send_keys
from pywinauto.mouse import click
import win32clipboard


def capture(hwnd, name):
    time.sleep(0.6)
    left, top, right, bottom = win32gui.GetWindowRect(hwnd)
    width, height = right - left, bottom - top
    dc = win32gui.GetWindowDC(hwnd)
    src = win32ui.CreateDCFromHandle(dc)
    dst = src.CreateCompatibleDC()
    bmp = win32ui.CreateBitmap()
    bmp.CreateCompatibleBitmap(src, width, height)
    dst.SelectObject(bmp)
    ctypes.windll.user32.PrintWindow(hwnd, dst.GetSafeHdc(), 2)
    image = Image.frombuffer("RGB", (width, height), bmp.GetBitmapBits(True), "raw", "BGRX", 0, 1)
    image.save(out / (name + ".png"))
    dst.DeleteDC()
    src.DeleteDC()
    win32gui.ReleaseDC(hwnd, dc)
    win32gui.DeleteObject(bmp.GetHandle())
    # Keep a compact preview of this synthetic test document in the job log.
    encoded = base64.b64encode((out / (name + ".png")).read_bytes()).decode()
    for chunk in re.findall(".{1,3000}", encoded):
        print("preview-" + name + " " + chunk)


def open_app():
    proc = subprocess.Popen([str(exe), "--new-window", str(path)])
    for _ in range(60):
        windows = []
        def find(hwnd, unused):
            if win32process.GetWindowThreadProcessId(hwnd)[1] == proc.pid and win32gui.IsWindowVisible(hwnd):
                windows.append((hwnd, win32gui.GetWindowText(hwnd)))
        win32gui.EnumWindows(find, None)
        for hwnd, title in windows:
            if path.stem in title:
                print("Opened:", title)
                win32gui.ShowWindow(hwnd, 9)
                win32gui.MoveWindow(hwnd, 20, 20, 940, 740, True)
                if win32gui.GetForegroundWindow() != hwnd:
                    send_keys("%")
                    win32gui.SetForegroundWindow(hwnd)
                time.sleep(1)
                return proc, hwnd
        time.sleep(0.5)
    raise RuntimeError((windows, proc.poll()))


def key(hwnd, sequence):
    assert win32gui.GetForegroundWindow() == hwnd, "Editor lost focus"
    if sequence[0].isalpha():
        win32clipboard.OpenClipboard()
        try:
            win32clipboard.EmptyClipboard()
            win32clipboard.SetClipboardText(sequence, 13)
        finally:
            win32clipboard.CloseClipboard()
        send_keys("^v", vk_packet=False)
    else:
        send_keys(sequence, with_spaces=True, pause=0.085, vk_packet=False)
    time.sleep(0.15)


def close(proc, hwnd):
    win32gui.PostMessage(hwnd, 0x10, 0, 0)
    proc.wait(timeout=12)


path.write_text("시작", encoding="utf-8")
proc, hwnd = open_app()
left, top, *_ = win32gui.GetWindowRect(hwnd)
click(coords=(left + 82, top + 112))
time.sleep(0.5)
key(hwnd, "^a")
send_keys("한글", pause=0.1, vk_packet=True)
key(hwnd, "^s")
time.sleep(1)
print("Unicode probe:", repr(path.read_text(encoding="utf-8-sig")))
key(hwnd, "^a")
for keys in ("첫 문단", "{ENTER}", "두 번째", "{ENTER 2}", "세 번째", "{ENTER 3}",
             "마지막", "+{ENTER}", "다음 줄", "+{ENTER}", "+{ENTER}", "끝"):
    key(hwnd, keys)
capture(hwnd, "edited")
key(hwnd, "^s")
time.sleep(1)
disk = path.read_bytes()
(out / "saved.md").write_bytes(disk)
print("Saved:", repr(disk.decode("utf-8-sig")))
close(proc, hwnd)
proc, hwnd = open_app()
capture(hwnd, "reopened")
key(hwnd, "^s")
time.sleep(1)
assert path.read_bytes() == disk, "Saving twice changed the source"
# Reach the first blank paragraph using the keyboard after reopening.
left, top, *_ = win32gui.GetWindowRect(hwnd)
click(coords=(left + 82, top + 112))
key(hwnd, "^{HOME}")
key(hwnd, "{DOWN 2}")
key(hwnd, "채움")
key(hwnd, "^s")
time.sleep(1)
capture(hwnd, "filled")
print("After filling the first blank:", repr(path.read_text(encoding="utf-8-sig")))
assert path.read_bytes() == disk.replace(b"&nbsp;", "채움".encode(), 1)
close(proc, hwnd)
assert disk.count(b"&nbsp;") == 3
assert "첫 문단" in disk.decode("utf-8-sig")
