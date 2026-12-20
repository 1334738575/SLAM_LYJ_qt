#!/usr/bin/env python3
# -*- coding: utf-8 -*-
"""Browser remote control for the running FastSFM Studio Qt window.

The Qt application can sit behind other desktop windows; this helper renders
its window with PrintWindow and forwards mouse/keyboard events with
PostMessage, so the whole UI is operable from a normal web page.

Usage:
    python UI/remote_control.py --pid 12345 --port 8765
"""

import ctypes
import ctypes.wintypes as wt
import json
import socket
import struct
import sys
import threading
import time
import zlib
from http.server import BaseHTTPRequestHandler, ThreadingHTTPServer

import numpy as np

user32 = ctypes.WinDLL("user32", use_last_error=True)
gdi32 = ctypes.WinDLL("gdi32", use_last_error=True)
kernel32 = ctypes.WinDLL("kernel32", use_last_error=True)

user32.GetForegroundWindow.restype = wt.HWND
user32.SetForegroundWindow.argtypes = [wt.HWND]
user32.SetFocus.argtypes = [wt.HWND]
user32.AttachThreadInput.argtypes = [wt.DWORD, wt.DWORD, wt.BOOL]
kernel32.GetCurrentThreadId.restype = wt.DWORD
user32.SendInput.argtypes = [wt.UINT, ctypes.c_void_p, ctypes.c_int]
user32.SendInput.restype = wt.UINT

ULONG_PTR = ctypes.c_ulonglong if ctypes.sizeof(ctypes.c_void_p) == 8 else ctypes.c_ulong


class KEYBDINPUT(ctypes.Structure):
    _fields_ = [("wVk", wt.WORD), ("wScan", wt.WORD), ("dwFlags", wt.DWORD),
                ("time", wt.DWORD), ("dwExtraInfo", ULONG_PTR)]


class MOUSEINPUT(ctypes.Structure):
    _fields_ = [("dx", wt.LONG), ("dy", wt.LONG), ("mouseData", wt.DWORD),
                ("dwFlags", wt.DWORD), ("time", wt.DWORD),
                ("dwExtraInfo", ULONG_PTR)]


class HARDWAREINPUT(ctypes.Structure):
    _fields_ = [("uMsg", wt.DWORD), ("wParamL", wt.WORD), ("wParamH", wt.WORD)]


class INPUTUNION(ctypes.Union):
    _fields_ = [("ki", KEYBDINPUT), ("mi", MOUSEINPUT), ("hi", HARDWAREINPUT)]


class INPUT(ctypes.Structure):
    _anonymous_ = ("u",)
    _fields_ = [("type", wt.DWORD), ("u", INPUTUNION)]


KEYEVENTF_KEYUP = 0x0002
KEYEVENTF_UNICODE = 0x0004

user32.GetClientRect.argtypes = [wt.HWND, ctypes.POINTER(wt.RECT)]
user32.GetWindowRect.argtypes = [wt.HWND, ctypes.POINTER(wt.RECT)]
user32.PrintWindow.argtypes = [wt.HWND, wt.HDC, wt.UINT]
user32.PrintWindow.restype = wt.BOOL
user32.GetDC.argtypes = [wt.HWND]
user32.GetDC.restype = wt.HDC
user32.ReleaseDC.argtypes = [wt.HWND, wt.HDC]
user32.IsWindowVisible.argtypes = [wt.HWND]
user32.IsWindowVisible.restype = wt.BOOL
user32.GetWindowThreadProcessId.argtypes = [wt.HWND, ctypes.POINTER(wt.DWORD)]
user32.ClientToScreen.argtypes = [wt.HWND, ctypes.POINTER(wt.POINT)]
user32.ScreenToClient.argtypes = [wt.HWND, ctypes.POINTER(wt.POINT)]
user32.GetWindowTextW.argtypes = [wt.HWND, wt.LPWSTR, ctypes.c_int]
user32.PostMessageW.argtypes = [wt.HWND, wt.UINT, wt.WPARAM, wt.LPARAM]
user32.PostMessageW.restype = wt.BOOL

gdi32.CreateCompatibleDC.argtypes = [wt.HDC]
gdi32.CreateCompatibleDC.restype = wt.HDC
gdi32.CreateCompatibleBitmap.argtypes = [wt.HDC, ctypes.c_int, ctypes.c_int]
gdi32.CreateCompatibleBitmap.restype = wt.HBITMAP
gdi32.SelectObject.argtypes = [wt.HDC, wt.HGDIOBJ]
gdi32.SelectObject.restype = wt.HGDIOBJ
gdi32.DeleteObject.argtypes = [wt.HGDIOBJ]
gdi32.DeleteDC.argtypes = [wt.HDC]
gdi32.BitBlt.argtypes = [wt.HDC, ctypes.c_int, ctypes.c_int, ctypes.c_int, ctypes.c_int,
                         wt.HDC, ctypes.c_int, ctypes.c_int, wt.DWORD]
gdi32.BitBlt.restype = wt.BOOL
gdi32.GetDIBits.argtypes = [wt.HDC, wt.HBITMAP, wt.UINT, wt.UINT,
                            ctypes.c_void_p, ctypes.c_void_p, wt.UINT]
gdi32.GetDIBits.restype = ctypes.c_int


class BITMAPINFOHEADER(ctypes.Structure):
    _fields_ = [
        ("biSize", wt.DWORD), ("biWidth", wt.LONG), ("biHeight", wt.LONG),
        ("biPlanes", wt.WORD), ("biBitCount", wt.WORD), ("biCompression", wt.DWORD),
        ("biSizeImage", wt.DWORD), ("biXPelsPerMeter", wt.LONG),
        ("biYPelsPerMeter", wt.LONG), ("biClrUsed", wt.DWORD),
        ("biClrImportant", wt.DWORD)]


class BITMAPINFO(ctypes.Structure):
    _fields_ = [("bmiHeader", BITMAPINFOHEADER), ("bmiColors", wt.DWORD * 3)]


WM_MOUSEMOVE = 0x0200
WM_LBUTTONDOWN = 0x0201
WM_LBUTTONUP = 0x0202
WM_LBUTTONDBLCLK = 0x0203
WM_RBUTTONDOWN = 0x0204
WM_RBUTTONUP = 0x0205
WM_MBUTTONDOWN = 0x0207
WM_MBUTTONUP = 0x0208
WM_MOUSEWHEEL = 0x020A
WM_KEYDOWN = 0x0100
WM_KEYUP = 0x0101
WM_CHAR = 0x0102

MK_LBUTTON = 0x0001
MK_RBUTTON = 0x0002
MK_MBUTTON = 0x0010

VK = {
    "Backspace": 0x08, "Tab": 0x09, "Enter": 0x0D, "Escape": 0x1B,
    "Space": 0x20, " ": 0x20, "PageUp": 0x21, "PageDown": 0x22,
    "End": 0x23, "Home": 0x24, "ArrowLeft": 0x25, "ArrowUp": 0x26,
    "ArrowRight": 0x27, "ArrowDown": 0x28, "Delete": 0x2E,
}

state_lock = threading.Lock()
frame_lock = threading.Lock()
CONTROL_PORT = 8766
LAST = {"x": 0, "y": 0}
frame_cache = {"time": 0.0, "png": b"", "w": 0, "h": 0}
active_hwnd = {"value": 0, "main": 0, "pid": 0, "client": (0, 0, 0, 0)}


def control_command(payload):
    try:
        with socket.create_connection(("127.0.0.1", CONTROL_PORT), timeout=0.6) as connection:
            connection.sendall((json.dumps(payload) + "\n").encode("utf-8"))
            connection.settimeout(0.6)
            reply = connection.recv(128)
            return reply
    except OSError:
        return None


def app_window_list(pid):
    result = []
    EnumProc = ctypes.WINFUNCTYPE(wt.BOOL, wt.HWND, wt.LPARAM)

    def callback(hwnd, lparam):
        p = wt.DWORD()
        user32.GetWindowThreadProcessId(hwnd, ctypes.byref(p))
        if p.value != pid or not user32.IsWindowVisible(hwnd):
            return True
        rect = wt.RECT()
        user32.GetWindowRect(hwnd, ctypes.byref(rect))
        w = rect.right - rect.left
        h = rect.bottom - rect.top
        if w <= 8 or h <= 8:
            return True
        title = ctypes.create_unicode_buffer(512)
        user32.GetWindowTextW(hwnd, title, 512)
        client = wt.RECT()
        user32.GetClientRect(hwnd, ctypes.byref(client))
        result.append({
            "hwnd": hwnd,
            "title": title.value,
            "rect": (rect.left, rect.top, rect.right, rect.bottom),
            "client": (client.right - client.left, client.bottom - client.top),
            "area": (client.right - client.left) * (client.bottom - client.top),
        })
        return True

    user32.EnumWindows(EnumProc(callback), 0)
    return result


def select_main(pid):
    windows = app_window_list(pid)
    if not windows:
        return None
    windows.sort(key=lambda item: item["area"], reverse=True)
    return windows[0]


def capture_window(hwnd, client_only):
    rect = wt.RECT()
    if client_only:
        user32.GetClientRect(hwnd, ctypes.byref(rect))
    else:
        user32.GetWindowRect(hwnd, ctypes.byref(rect))
    w = rect.right - rect.left
    h = rect.bottom - rect.top
    if w <= 0 or h <= 0:
        return None, 0, 0
    screen_dc = user32.GetDC(None)
    mem_dc = gdi32.CreateCompatibleDC(screen_dc)
    bitmap = gdi32.CreateCompatibleBitmap(screen_dc, w, h)
    old = gdi32.SelectObject(mem_dc, bitmap)
    flags = 3 if client_only else 2
    ok = user32.PrintWindow(hwnd, mem_dc, flags)
    if not ok:
        window_dc = user32.GetDC(hwnd)
        gdi32.BitBlt(mem_dc, 0, 0, w, h, window_dc, 0, 0, 0x00CC0020)
        user32.ReleaseDC(hwnd, window_dc)
    info = BITMAPINFO()
    info.bmiHeader.biSize = ctypes.sizeof(BITMAPINFOHEADER)
    info.bmiHeader.biWidth = w
    info.bmiHeader.biHeight = -h
    info.bmiHeader.biPlanes = 1
    info.bmiHeader.biBitCount = 32
    info.bmiHeader.biCompression = 0
    buffer = ctypes.create_string_buffer(w * h * 4)
    lines = gdi32.GetDIBits(mem_dc, bitmap, 0, h, buffer, ctypes.byref(info), 0)
    gdi32.SelectObject(mem_dc, old)
    gdi32.DeleteObject(bitmap)
    gdi32.DeleteDC(mem_dc)
    user32.ReleaseDC(None, screen_dc)
    if lines != h:
        return None, 0, 0
    pixels = np.frombuffer(buffer.raw, dtype=np.uint8).reshape(h, w, 4)
    return np.array(pixels[:, :, 2::-1], copy=True), w, h


def compose_frame(pid):
    main = select_main(pid)
    if main is None:
        return None, 0, 0
    main_hwnd = main["hwnd"]
    rgb, w, h = capture_window(main_hwnd, True)
    if rgb is None:
        return None, 0, 0
    origin = wt.POINT(0, 0)
    user32.ClientToScreen(main_hwnd, ctypes.byref(origin))
    windows = app_window_list(pid)
    # EnumWindows returns top-to-bottom; paint the extras bottom-to-top over
    # the main window so combobox popups and dialogs appear in the stream.
    extras = [item for item in windows if item["hwnd"] != main_hwnd]
    for item in reversed(extras):
        prgb, pw, ph = capture_window(item["hwnd"], False)
        if prgb is None:
            continue
        left, top, right, bottom = item["rect"]
        x = left - origin.x
        y = top - origin.y
        x0 = max(0, x)
        y0 = max(0, y)
        x1 = min(w, x + pw)
        y1 = min(h, y + ph)
        if x1 <= x0 or y1 <= y0:
            continue
        sx0 = x0 - x
        sy0 = y0 - y
        rgb[y0:y1, x0:x1] = prgb[sy0:sy0 + (y1 - y0), sx0:sx0 + (x1 - x0)]
    with state_lock:
        active_hwnd["main"] = main_hwnd
        active_hwnd["pid"] = pid
        active_hwnd["client"] = (origin.x, origin.y, w, h)
        if not active_hwnd["value"]:
            active_hwnd["value"] = main_hwnd
    return rgb, w, h


def encode_png(rgb):
    h, w, _ = rgb.shape
    raw = bytearray()
    for y in range(h):
        raw.append(0)
        raw += rgb[y].tobytes()
    compressed = zlib.compress(bytes(raw), 3)

    def chunk(tag, data):
        return (struct.pack(">I", len(data)) + tag + data +
                struct.pack(">I", zlib.crc32(tag + data) & 0xFFFFFFFF))

    return (b"\x89PNG\r\n\x1a\n" +
            chunk(b"IHDR", struct.pack(">IIBBBBB", w, h, 8, 2, 0, 0, 0)) +
            chunk(b"IDAT", compressed) + chunk(b"IEND", b""))


def get_frame():
    with frame_lock:
        now = time.time()
        if frame_cache["png"] and now - frame_cache["time"] < 0.18:
            return frame_cache["png"], frame_cache["w"], frame_cache["h"]
        with state_lock:
            pid = active_hwnd["pid"]
        rgb, w, h = compose_frame(pid)
        if rgb is None:
            return b"", 0, 0
        png = encode_png(rgb)
        frame_cache.update({"time": time.time(), "png": png, "w": w, "h": h})
        return png, w, h


def screen_point(x, y):
    with state_lock:
        ox, oy, w, h = active_hwnd["client"]
    return ox + int(x), oy + int(y)


def target_window(px, py):
    with state_lock:
        pid = active_hwnd["pid"]
        main = active_hwnd["main"]
    candidates = []
    for item in app_window_list(pid):
        left, top, right, bottom = item["rect"]
        if left <= px < right and top <= py < bottom:
            candidates.append(item["hwnd"])
    # app_window_list is in z-order (top first)
    for hwnd in candidates:
        if hwnd != main:
            return hwnd
    return main


def point_in_window(hwnd, px, py):
    pt = wt.POINT(px, py)
    user32.ScreenToClient(hwnd, ctypes.byref(pt))
    return pt.x, pt.y


def lparam(x, y):
    return ((int(y) & 0xFFFF) << 16) | (int(x) & 0xFFFF)


def post_mouse(message, x, y, wparam=0, screen_coords=False):
    px, py = screen_point(x, y)
    hwnd = target_window(px, py)
    cx, cy = point_in_window(hwnd, px, py)
    if screen_coords:
        user32.PostMessageW(hwnd, message, wparam,
                            lparam((px & 0xFFFF), (py & 0xFFFF)))
    else:
        user32.PostMessageW(hwnd, message, wparam, lparam(cx, cy))
    with state_lock:
        active_hwnd["value"] = hwnd
    return hwnd


def current_key_target():
    with state_lock:
        pid = active_hwnd["pid"]
        main = active_hwnd["main"]
        active = active_hwnd["value"]
    windows = app_window_list(pid)
    popups = [item for item in windows if item["hwnd"] != main]
    if popups:
        return popups[0]["hwnd"]
    if active:
        return active
    return main


def send_key(key, down):
    vk = VK.get(key)
    if vk is None:
        if len(key) == 1:
            vk = ord(key.upper())
        else:
            return
    hwnd = current_key_target()
    user32.PostMessageW(hwnd, WM_KEYDOWN if down else WM_KEYUP, vk, 0)


def bring_to_foreground(hwnd):
    previous = user32.GetForegroundWindow()
    if previous == hwnd:
        return previous
    fg_thread = user32.GetWindowThreadProcessId(previous, None)
    current_thread = kernel32.GetCurrentThreadId()
    attached = False
    if fg_thread:
        attached = bool(user32.AttachThreadInput(current_thread, fg_thread, True))
    user32.SetForegroundWindow(hwnd)
    user32.SetFocus(hwnd)
    if attached:
        user32.AttachThreadInput(current_thread, fg_thread, False)
    time.sleep(0.05)
    return previous


def send_unicode_char(character):
    code = ord(character)
    down = INPUT(type=1, ki=KEYBDINPUT(0, code, KEYEVENTF_UNICODE, 0, 0))
    up = INPUT(type=1, ki=KEYBDINPUT(0, code, KEYEVENTF_UNICODE | KEYEVENTF_KEYUP, 0, 0))
    events = (INPUT * 2)(down, up)
    user32.SendInput(2, ctypes.byref(events), ctypes.sizeof(INPUT))


def send_virtual_key(vk):
    down = INPUT(type=1, ki=KEYBDINPUT(vk, 0, 0, 0, 0))
    up = INPUT(type=1, ki=KEYBDINPUT(vk, 0, KEYEVENTF_KEYUP, 0, 0))
    events = (INPUT * 2)(down, up)
    user32.SendInput(2, ctypes.byref(events), ctypes.sizeof(INPUT))


def send_char(text):
    hwnd = current_key_target()
    previous = bring_to_foreground(hwnd)
    try:
        for ch in text:
            if ch == "\n" or ch == "\r":
                send_virtual_key(VK["Enter"])
            else:
                send_unicode_char(ch)
        time.sleep(0.05)
    finally:
        if previous and previous != hwnd:
            user32.SetForegroundWindow(previous)


def handle_input(event):
    kind = event.get("type")
    if kind in ("down", "up", "move", "dblclick"):
        x, y = event.get("x", 0), event.get("y", 0)
        LAST["x"], LAST["y"] = int(x), int(y)
        button = int(event.get("button", 0))
        if kind == "move":
            post_mouse(WM_MOUSEMOVE, x, y, MK_LBUTTON)
        elif kind == "down":
            message = WM_RBUTTONDOWN if button == 2 else (
                WM_MBUTTONDOWN if button == 1 else WM_LBUTTONDOWN)
            state = MK_RBUTTON if button == 2 else (
                MK_MBUTTON if button == 1 else MK_LBUTTON)
            post_mouse(message, x, y, state)
        elif kind == "up":
            message = WM_RBUTTONUP if button == 2 else (
                WM_MBUTTONUP if button == 1 else WM_LBUTTONUP)
            post_mouse(message, x, y)
        elif kind == "dblclick":
            post_mouse(WM_LBUTTONDBLCLK, x, y, MK_LBUTTON)
    elif kind == "wheel":
        x, y = event.get("x", 0), event.get("y", 0)
        LAST["x"], LAST["y"] = int(x), int(y)
        delta = int(event.get("delta", 120))
        wparam = (delta & 0xFFFF) << 16
        post_mouse(WM_MOUSEWHEEL, x, y, wparam, screen_coords=True)
    elif kind == "key":
        payload = {"cmd": "key", "key": event.get("key", ""),
                   "down": bool(event.get("down", True)),
                   "x": LAST["x"], "y": LAST["y"]}
        if control_command(payload) is None:
            send_key(event.get("key", ""), bool(event.get("down", True)))
    elif kind == "text":
        payload = {"cmd": "text", "text": str(event.get("text", "")),
                   "x": LAST["x"], "y": LAST["y"]}
        if control_command(payload) is None:
            send_char(str(event.get("text", "")))


INDEX_HTML = r"""<!doctype html>
<html lang="zh-CN"><head><meta charset="utf-8">
<title>FastSFM Studio 远程操作</title>
<style>
html,body{margin:0;height:100%;background:#151a21;color:#d7dde8;
  font-family:"Microsoft YaHei UI","Segoe UI",sans-serif;}
.bar{display:flex;align-items:center;gap:10px;padding:7px 12px;background:#20252e;
  border-bottom:1px solid #333a46;font-size:13px;position:sticky;top:0;z-index:5;}
.bar b{color:#9fc3ea}
.bar .sp{flex:1}
#status{color:#62c98a}
.page{display:flex;justify-content:center;padding:8px;height:calc(100% - 92px);box-sizing:border-box;}
#screen{max-width:100%;max-height:100%;object-fit:contain;cursor:default;
  box-shadow:0 0 0 1px #333a46;background:#0e1116;image-rendering:auto;}
.hint{color:#8c9bb0;font-size:12px}
input[type=text]{background:#242a34;border:1px solid #39414f;color:#d7dde8;
  border-radius:4px;padding:5px 8px;width:340px;}
button{background:#2b3340;border:1px solid #3a4557;color:#d7dde8;border-radius:4px;
  padding:5px 10px;cursor:pointer;}
button:hover{background:#354052}
</style></head><body>
<div class="bar"><b>FastSFM Studio 远程操作</b>
  <span id="status">连接中…</span>
  <span class="hint">点击画面 = 点击应用；左键拖拽旋转，滚轮缩放，双击适应视图</span>
  <span class="sp"></span>
  <span id="size" class="hint"></span>
  <button onclick="toggleFull()">全屏</button>
</div>
<div class="page"><img id="screen" tabindex="0" alt="FastSFM Studio"></div>
<div class="bar"><input id="text" type="text"
  placeholder="输入文本或路径，回车发送到当前焦点输入框">
  <button onclick="sendText()">发送文本</button>
  <span class="hint">下拉框可先点击再按 ↑/↓/Enter 选择</span>
</div>
<script>
const img=document.getElementById('screen');
const statusEl=document.getElementById('status');
const sizeEl=document.getElementById('size');
let online=false, down=false, lastMouse=null, frameUrl=null;

async function pull(){
  try{
    const r=await fetch('/frame?t='+Date.now(),{cache:'no-store'});
    if(!r.ok) throw new Error('http '+r.status);
    const blob=await r.blob();
    const url=URL.createObjectURL(blob);
    const old=frameUrl;
    img.onload=()=>{ if(old) URL.revokeObjectURL(old); };
    img.src=url; frameUrl=url;
    if(!online){ online=true; statusEl.textContent='已连接'; statusEl.style.color='#62c98a'; }
    sizeEl.textContent=img.naturalWidth+' × '+img.naturalHeight;
  }catch(e){
    online=false; statusEl.textContent='连接中断，重试中…'; statusEl.style.color='#ef7676';
  }
  setTimeout(pull, 220);
}
pull();

function coords(e){
  const r=img.getBoundingClientRect();
  const sx=img.naturalWidth / r.width;
  const sy=img.naturalHeight / r.height;
  return {x:Math.round((e.clientX-r.left)*sx), y:Math.round((e.clientY-r.top)*sy)};
}
function send(obj){
  fetch('/input',{method:'POST',headers:{'Content-Type':'application/json'},
    body:JSON.stringify(obj)}).catch(()=>{});
}
img.addEventListener('mousemove', e=>{ lastMouse=coords(e); if(down) send({type:'move',...lastMouse}); });
img.addEventListener('mousedown', e=>{
  e.preventDefault(); img.focus(); down=true; lastMouse=coords(e);
  send({type:'down',...lastMouse,button:e.button});
});
window.addEventListener('mouseup', e=>{
  if(!down) return; down=false;
  const p=coords(e); send({type:'up',...p,button:e.button});
});
img.addEventListener('contextmenu', e=>e.preventDefault());
img.addEventListener('dblclick', e=>{ const p=coords(e); send({type:'dblclick',...p}); });
img.addEventListener('wheel', e=>{
  e.preventDefault(); const p=coords(e);
  send({type:'wheel',...p,delta:-Math.sign(e.deltaY)*120});
},{passive:false});
document.addEventListener('keydown', e=>{
  if(e.target.tagName==='INPUT' || e.target.tagName==='TEXTAREA') return;
  if(e.key==='Control'||e.key==='Shift'||e.key==='Alt'||e.key==='Meta') return;
  if(e.key.length===1){ send({type:'text',text:e.key}); }
  else { send({type:'key',key:e.key,down:true}); }
  if(['Backspace','Tab','Enter','Escape','ArrowUp','ArrowDown','ArrowLeft','ArrowRight',
      'PageUp','PageDown','Home','End','Delete',' '].includes(e.key)) e.preventDefault();
});
document.addEventListener('keyup', e=>{
  if(e.target.tagName==='INPUT' || e.target.tagName==='TEXTAREA') return;
  if(e.key.length!==1) send({type:'key',key:e.key,down:false});
});
function sendText(){
  const input=document.getElementById('text');
  const text=input.value;
  if(!text) return;
  send({type:'text',text:text});
  input.value='';
}
document.getElementById('text').addEventListener('keydown', e=>{
  if(e.key==='Enter'){ e.preventDefault(); sendText(); }
});
function toggleFull(){
  if(document.fullscreenElement) document.exitFullscreen();
  else document.documentElement.requestFullscreen();
}
</script></body></html>
"""


class Handler(BaseHTTPRequestHandler):
    protocol_version = "HTTP/1.1"

    def log_message(self, fmt, *args):
        pass

    def _send(self, code, body, content_type):
        self.send_response(code)
        self.send_header("Content-Type", content_type)
        self.send_header("Content-Length", str(len(body)))
        self.send_header("Cache-Control", "no-store")
        self.end_headers()
        self.wfile.write(body)

    def do_GET(self):
        if self.path in ("/", "/index.html"):
            body = INDEX_HTML.encode("utf-8")
            self._send(200, body, "text/html; charset=utf-8")
        elif self.path.startswith("/frame"):
            png, w, h = get_frame()
            if not png:
                self._send(503, b"window capture failed", "text/plain; charset=utf-8")
                return
            self._send(200, png, "image/png")
        elif self.path.startswith("/health"):
            self._send(200, b"ok", "text/plain")
        else:
            self._send(404, b"not found", "text/plain")

    def do_POST(self):
        if self.path != "/input":
            self._send(404, b"not found", "text/plain")
            return
        length = int(self.headers.get("Content-Length", "0"))
        raw = self.rfile.read(length)
        try:
            event = json.loads(raw.decode("utf-8"))
            handle_input(event)
            self._send(200, b"ok", "text/plain")
        except Exception as exc:
            self._send(400, str(exc).encode("utf-8"), "text/plain; charset=utf-8")


def resolve_pid(arg_pid):
    if arg_pid:
        return int(arg_pid)
    EnumProc = ctypes.WINFUNCTYPE(wt.BOOL, wt.HWND, wt.LPARAM)
    found = []

    def callback(hwnd, lparam):
        buf = ctypes.create_unicode_buffer(512)
        user32.GetWindowTextW(hwnd, buf, 512)
        if "FastSFM Studio" in buf.value:
            pid = wt.DWORD()
            user32.GetWindowThreadProcessId(hwnd, ctypes.byref(pid))
            found.append(pid.value)
        return True

    user32.EnumWindows(EnumProc(callback), 0)
    return found[0] if found else 0


def main():
    global CONTROL_PORT
    pid_arg = None
    port = 8765
    args = sys.argv[1:]
    for i, arg in enumerate(args):
        if arg == "--pid" and i + 1 < len(args):
            pid_arg = args[i + 1]
        elif arg == "--port" and i + 1 < len(args):
            port = int(args[i + 1])
        elif arg == "--control-port" and i + 1 < len(args):
            CONTROL_PORT = int(args[i + 1])
    pid = resolve_pid(pid_arg)
    if not pid:
        print("FastSFM Studio window not found; start fastsfm_ui.exe first.")
        return 2
    with state_lock:
        active_hwnd["pid"] = pid
    main_window = select_main(pid)
    if main_window is None:
        print("main window not found")
        return 2
    with state_lock:
        active_hwnd["main"] = main_window["hwnd"]
        active_hwnd["value"] = main_window["hwnd"]
    server = ThreadingHTTPServer(("127.0.0.1", port), Handler)
    server.daemon_threads = True
    print(f"FastSFM remote control: http://127.0.0.1:{port}/  (pid={pid}, hwnd={main_window['hwnd']})", flush=True)
    try:
        server.serve_forever()
    except KeyboardInterrupt:
        pass
    finally:
        server.server_close()
    return 0


if __name__ == "__main__":
    sys.exit(main())
