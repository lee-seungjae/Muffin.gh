"""Exercise the actual portable app on a disposable Windows desktop."""
import base64
import ctypes
import re
import subprocess
import time
from pathlib import Path

out = Path("evidence").resolve()
out.mkdir(exist_ok=True)
path = out / "한글 테스트.md"
exe = Path("app/Muffin.exe").resolve()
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
    links = re.findall(r"!\[\]\((assets/[a-f0-9-]+\.png)\)", text)
    assert len(links) == len(set(links)) == count
    assert len(list((document.parent / "assets").glob("*.png"))) == count
    assert not list(document.parent.glob("*.png"))
    for href in links:
        png = document.parent / href
        assert str(uuid.UUID(png.stem)) == png.stem
        with Image.open(png) as image:
            assert image.format == "PNG"
            assert image.size == original.size
            assert image.convert("RGB").tobytes() == original.tobytes()
    return links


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
verify_links(path, 2)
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
verify_links(path, 2)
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
close(proc, hwnd)
print("Verified rendered and source paste, reopen, cancel, Save As and PNG pixels")
