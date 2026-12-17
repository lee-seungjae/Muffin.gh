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


# Capture only our own editor window and use its unmodified DIB as the
# clipboard payload. The Windows snipping tool also supplies a CF_DIB.
from io import BytesIO
import uuid


def clipboard_bitmap():
    win32clipboard.OpenClipboard()
    try:
        win32clipboard.EmptyClipboard()
        win32clipboard.SetClipboardData(8, dib)
    finally:
        win32clipboard.CloseClipboard()


def paste_and_save(hwnd):
    clipboard_bitmap()
    key(hwnd, "^v")
    time.sleep(0.8)
    key(hwnd, "^s")
    time.sleep(0.8)


def verify_links(document, count):
    text = document.read_text(encoding="utf-8-sig")
    print("Image document:", repr(text))
    assets = document.stem + ".assets"
    links = re.findall(r"!\[\]\(<?(" + re.escape(assets) + r"/[a-f0-9-]+\.png)>?\)", text)
    assert len(links) == len(set(links)) == count
    assert len(list((document.parent / assets).glob("*.png"))) == count
    assert not list(document.parent.glob("*.png"))
    for href in links:
        png = document.parent / href
        assert str(uuid.UUID(png.stem)) == png.stem
        with Image.open(png) as image:
            assert image.format == "PNG"
            assert image.size == original.size
            assert image.convert("RGB").tobytes() == original.tobytes()
    return links


# Exercise commands without built-in shortcuts via the portable settings UI format.
settings = exe.parent / "Data/settings/Muffin/Muffin.ini"
settings.parent.mkdir(parents=True, exist_ok=True)
assert (exe.parent / "Muffin.portable").is_file() and not settings.exists()
settings.write_text("""[shortcuts]
format.subscript=Ctrl+Shift+F6
format.superscript=Ctrl+Shift+F7
image.resize_50=Ctrl+Shift+F8
file.move_to=Ctrl+Shift+F9
""", encoding="utf-8")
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
capture(hwnd, "breaks-reopened")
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


folder = out / "한글 문서"
folder.mkdir(exist_ok=True)
path = folder / "테스트 문서.md"
path.write_text("캡처 이미지 붙여넣기 테스트", encoding="utf-8")
proc, hwnd = open_app()
left, top, *_ = win32gui.GetWindowRect(hwnd)
click(coords=(left + 82, top + 112))
time.sleep(0.5)
capture(hwnd, "original")
original = Image.open(out / "original.png").convert("RGB")
bmp = BytesIO()
original.save(bmp, "BMP")
dib = bmp.getvalue()[14:]
key(hwnd, "^{END}")
key(hwnd, "{ENTER}")
paste_and_save(hwnd)
capture(hwnd, "rendered")
verify_links(path, 1)
close(proc, hwnd)
proc, hwnd = open_app()
capture(hwnd, "reopened")
left, top, *_ = win32gui.GetWindowRect(hwnd)
click(coords=(left + 82, top + 112))
key(hwnd, "^/")
time.sleep(1)
key(hwnd, "^{END}")
key(hwnd, "{ENTER 2}")
paste_and_save(hwnd)
capture(hwnd, "source")
links = verify_links(path, 2)
# Duplicate one link and orphan the other. Only the second PNG should go to trash.
assets = path.with_suffix(".assets")
(assets / "keep.txt").write_text("keep", encoding="utf-8")
key(hwnd, "^a")
key(hwnd, "이미지 두 번\n\n![](<" + links[0] + ">)\n\n![](<" + links[0] + ">)")
key(hwnd, "^s")
time.sleep(1)
print("After cleanup:", repr(path.read_text(encoding="utf-8-sig")), list(assets.iterdir()))
assert (folder / links[0]).is_file() and not (folder / links[1]).exists()
assert (assets / "keep.txt").read_text() == "keep"
capture(hwnd, "cleanup")
key(hwnd, "^/")
time.sleep(0.6)
key(hwnd, "^n")
time.sleep(1)
key(hwnd, "새 문서")
key(hwnd, "{ENTER}")


def paste_in_untitled():
    clipboard_bitmap()
    key(hwnd, "^v")
    for _ in range(50):
        dialog = win32gui.GetForegroundWindow()
        if win32gui.GetClassName(dialog) == "#32770":
            time.sleep(0.5)
            return dialog
        time.sleep(0.2)
    raise RuntimeError("No Save As dialog")


dialog = paste_in_untitled()
key(dialog, "{ESC}")
time.sleep(1)
assert (folder / links[0]).exists()
dialog = paste_in_untitled()
new_folder = out / "new"
new_folder.mkdir(exist_ok=True)
target = new_folder / "note.md"
key(dialog, "^a")
send_keys(str(target), with_spaces=True, pause=0.03)
key(dialog, "{ENTER}")
time.sleep(2)
key(hwnd, "^s")
time.sleep(1)
capture(hwnd, "new")
verify_links(target, 1)
# Save a second copy through the actual native dialog.
key(hwnd, "^+s")
time.sleep(1)
dialog = win32gui.GetForegroundWindow()
assert win32gui.GetClassName(dialog) == "#32770"
key(dialog, "^a")
copy = new_folder / "Guide.md"
send_keys(str(copy), with_spaces=True, pause=0.03)
key(dialog, "{ENTER}")
time.sleep(2)
verify_links(copy, 1)
verify_links(target, 1)
capture(hwnd, "copy")
archive = new_folder / "archive"
archive.mkdir(exist_ok=True)
moved = archive / "README.md"
key(hwnd, "^+{F9}")
time.sleep(1)
dialog = win32gui.GetForegroundWindow()
assert win32gui.GetClassName(dialog) == "#32770", win32gui.GetWindowText(dialog)
key(dialog, "^a")
send_keys(str(moved), with_spaces=True, pause=0.03)
key(dialog, "{ENTER}")
time.sleep(3)
capture(hwnd, "moved")
verify_links(moved, 1)
assert not copy.exists() and not copy.with_suffix(".assets").exists()
verify_links(target, 1)
key(hwnd, "^s")
time.sleep(1)
verify_links(moved, 1)
close(proc, hwnd)
path = out / "style.md"
path.write_text("밑줄 테스트", encoding="utf-8")
proc, hwnd = open_app()
left, top, *_ = win32gui.GetWindowRect(hwnd)
click(coords=(left + 82, top + 112))
key(hwnd, "^{HOME}")
key(hwnd, "+{RIGHT 2}")
key(hwnd, "^u")
key(hwnd, "^s")
time.sleep(1)
print("Underlined:", repr(path.read_text(encoding="utf-8-sig")))
capture(hwnd, "underline")
assert "<ins>밑줄</ins> 테스트" in path.read_text(encoding="utf-8-sig")
close(proc, hwnd)
for command, name in [("^+{F6}", "sub"), ("^+{F7}", "sup")]:
    path = out / (name + ".md")
    path.write_text("수식 예시", encoding="utf-8")
    proc, hwnd = open_app()
    left, top, *_ = win32gui.GetWindowRect(hwnd)
    click(coords=(left + 82, top + 112))
    key(hwnd, "^{HOME}")
    key(hwnd, "+{RIGHT 2}")
    key(hwnd, command)
    key(hwnd, "^s")
    time.sleep(1)
    print(name, repr(path.read_text(encoding="utf-8-sig")))
    assert f"<{name}>수식</{name}>" in path.read_text(encoding="utf-8-sig")
    close(proc, hwnd)

path = out / "resize.md"
path.write_text("![캡처](original.png)", encoding="utf-8")
proc, hwnd = open_app()
left, top, *_ = win32gui.GetWindowRect(hwnd)
click(coords=(left + 82, top + 112))
key(hwnd, "^{HOME}")
key(hwnd, "^+{F8}")
key(hwnd, "^s")
time.sleep(1)
capture(hwnd, "resized")
print("Resized:", repr(path.read_text(encoding="utf-8-sig")))
assert f'width="{original.width // 2}"' in path.read_text(encoding="utf-8-sig")
close(proc, hwnd)
print("Verified rendered and source paste, reopen, cancel, Save As and PNG pixels")
