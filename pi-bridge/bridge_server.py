#!/usr/bin/env python3
"""
Eatstitch Pi Zero Wi-Fi-to-USB Bridge Server
============================================
Exposes a lightweight HTTP API and optional static web host (for Eatstitch's
standalone WebGL2 build) on a Raspberry Pi Zero / Zero 2 W configured as a
USB Mass Storage Gadget (g_mass_storage) for Brother embroidery machines.

Zero external Python dependencies (uses Python 3 standard library only).
"""

from __future__ import annotations

import argparse
import email.parser
import email.policy
import json
import logging
import mimetypes
import os
import posixpath
import re
import shutil
import signal
import struct
import subprocess
import sys
import threading
import time
import urllib.parse
from http import HTTPStatus
from http.server import BaseHTTPRequestHandler, ThreadingHTTPServer
from pathlib import Path
from typing import Any

logging.basicConfig(
    level=logging.INFO,
    format="%(asctime)s [%(levelname)s] %(message)s",
    datefmt="%Y-%m-%d %H:%M:%S",
)
log = logging.getLogger("eatstitch-bridge")

ALLOWED_EXTENSIONS = {".pes", ".pec", ".dst", ".jef", ".exp", ".vp3"}
MAX_UPLOAD_BYTES = 16 * 1024 * 1024  # 16 MiB (typical .pes is 10-200 KB)

FALLBACK_HTML = """<!doctype html>
<html lang="en">
<head>
<meta charset="utf-8" />
<meta name="viewport" content="width=device-width,initial-scale=1" />
<title>Eatstitch Pi Bridge</title>
<style>
  :root { color-scheme: dark; --bg:#121417; --card:#1b1f25; --fg:#e8ecf1; --muted:#9aa5b1; --accent:#4da3ff; --danger:#e05252; --ok:#38b37e; }
  body { margin:0; font-family:system-ui,-apple-system,sans-serif; background:var(--bg); color:var(--fg); padding:1.25rem; max-width:640px; margin-inline:auto; }
  h1 { font-size:1.35rem; margin:0 0 .25rem; }
  p.sub { color:var(--muted); margin:0 0 1.25rem; font-size:.9rem; }
  .card { background:var(--card); border-radius:12px; padding:1rem 1.1rem; margin-bottom:1rem; border:1px solid #2b313b; }
  .row { display:flex; align-items:center; justify-content:space-between; gap:.75rem; flex-wrap:wrap; }
  button { background:var(--accent); color:#091018; border:0; border-radius:8px; padding:.6rem 1rem; font-weight:600; cursor:pointer; font-size:.95rem; }
  button.sec { background:#2a313c; color:var(--fg); }
  button.del { background:transparent; color:var(--danger); border:1px solid #4a2828; padding:.35rem .65rem; font-size:.82rem; }
  button:disabled { opacity:.5; cursor:not-allowed; }
  input[type=file] { width:100%; margin:.5rem 0 .75rem; color:var(--fg); }
  ul { list-style:none; padding:0; margin:.5rem 0 0; }
  li { display:flex; justify-content:space-between; align-items:center; padding:.55rem 0; border-top:1px solid #272d36; gap:.5rem; }
  li:first-child { border-top:0; }
  .meta { color:var(--muted); font-size:.82rem; }
  #toast { min-height:1.3rem; font-size:.9rem; margin-top:.6rem; color:var(--ok); }
  #toast.err { color:var(--danger); }
</style>
</head>
<body>
  <h1>Eatstitch Pi Bridge</h1>
  <p class="sub">Wi-Fi &rarr; Virtual USB Flash Drive for Brother Embroidery Machines</p>

  <div class="card">
    <div class="row">
      <strong>Send Embroidery File</strong>
      <button class="sec" id="remountBtn" onclick="remountUsb()">Re-mount USB</button>
    </div>
    <input type="file" id="fileInput" accept=".pes,.pec,.dst,.jef,.exp,.vp3" />
    <button id="uploadBtn" onclick="uploadFile()">Send to Brother USB</button>
    <div id="toast"></div>
  </div>

  <div class="card">
    <div class="row">
      <strong>Files on Virtual USB (<span id="count">0</span>)</strong>
      <span class="meta" id="statusBadge">Loading...</span>
    </div>
    <ul id="fileList"></ul>
  </div>

<script>
const toast = (msg, err=false) => {
  const el = document.getElementById('toast');
  el.textContent = msg;
  el.className = err ? 'err' : '';
};

async function refresh() {
  try {
    const r = await fetch('/api/status');
    const data = await r.json();
    document.getElementById('statusBadge').textContent =
      (data.attached ? 'USB Attached' : 'USB Detached') + (data.dry_run ? ' (dry-run)' : '');
    const files = data.files || [];
    document.getElementById('count').textContent = files.length;
    const ul = document.getElementById('fileList');
    ul.innerHTML = files.length ? '' : '<li class="meta">No embroidery files yet.</li>';
    for (const f of files) {
      const li = document.createElement('li');
      const kb = (f.size / 1024).toFixed(1);
      li.innerHTML = `<div><div>${f.name}</div><div class="meta">${kb} KB</div></div>`;
      const btn = document.createElement('button');
      btn.className = 'del';
      btn.textContent = 'Delete';
      btn.onclick = () => deleteFile(f.name);
      li.appendChild(btn);
      ul.appendChild(li);
    }
  } catch (e) {
    toast('Failed to query bridge status: ' + e.message, true);
  }
}

async function uploadFile() {
  const input = document.getElementById('fileInput');
  if (!input.files.length) { toast('Pick a .pes file first.', true); return; }
  const file = input.files[0];
  const btn = document.getElementById('uploadBtn');
  btn.disabled = true;
  toast('Sending ' + file.name + ' and cycling Brother USB...');
  try {
    const buf = await file.arrayBuffer();
    const r = await fetch('/api/upload?name=' + encodeURIComponent(file.name), {
      method: 'POST',
      headers: { 'Content-Type': 'application/octet-stream' },
      body: buf
    });
    const data = await r.json();
    if (!r.ok) throw new Error(data.error || r.statusText);
    toast('Sent ' + data.name + ' — ready on Brother USB!');
    input.value = '';
    await refresh();
  } catch (e) {
    toast('Upload failed: ' + e.message, true);
  } finally {
    btn.disabled = false;
  }
}

async function deleteFile(name) {
  toast('Removing ' + name + '...');
  try {
    const r = await fetch('/api/files/' + encodeURIComponent(name), { method: 'DELETE' });
    const data = await r.json();
    if (!r.ok) throw new Error(data.error || r.statusText);
    toast('Removed ' + name + '.');
    await refresh();
  } catch (e) {
    toast('Delete failed: ' + e.message, true);
  }
}

async function remountUsb() {
  const btn = document.getElementById('remountBtn');
  btn.disabled = true;
  toast('Re-attaching virtual USB drive...');
  try {
    const r = await fetch('/api/remount', { method: 'POST' });
    const data = await r.json();
    if (!r.ok) throw new Error(data.error || r.statusText);
    toast('USB drive re-attached.');
    await refresh();
  } catch (e) {
    toast('Re-mount failed: ' + e.message, true);
  } finally {
    btn.disabled = false;
  }
}

refresh();
</script>
</body>
</html>
"""


def sanitize_brother_filename(raw_name: str) -> str:
    """Sanitize a filename to Brother-safe ASCII while preserving extension."""
    base = os.path.basename(raw_name.strip().replace("\\", "/"))
    stem, ext = os.path.splitext(base)
    ext = ext.lower()
    if ext not in ALLOWED_EXTENSIONS:
        raise ValueError(
            f"Unsupported extension '{ext or '(none)'}'. "
            f"Allowed: {', '.join(sorted(ALLOWED_EXTENSIONS))}"
        )
    # Brother machines handle plain ASCII best (avoid spaces/emoji/non-ASCII).
    safe_stem = re.sub(r"[^A-Za-z0-9_-]+", "_", stem).strip("_-")
    if not safe_stem:
        safe_stem = "design"
    safe_stem = safe_stem[:32]
    return f"{safe_stem}{ext}"


def detect_mbr_partition_offset(image_path: Path) -> int:
    """
    Read the MBR partition table (first 512 bytes) of the disk image and return
    the byte offset of partition 1. Returns 0 if no MBR signature is found
    (raw/superfloppy FAT32 image).
    """
    with image_path.open("rb") as f:
        mbr = f.read(512)
    if len(mbr) == 512 and mbr[510:512] == b"\x55\xaa":
        # Partition entry 1 starts at byte 446; LBA start sector is at +8 (454..458).
        part_type = mbr[446 + 4]
        lba_start = struct.unpack("<I", mbr[454:458])[0]
        if part_type != 0 and lba_start > 0:
            return lba_start * 512
    return 0


class UsbGadgetManager:
    """Manages g_mass_storage attach/detach and safe local FAT32 mounting."""

    def __init__(
        self,
        image_path: Path,
        mount_dir: Path,
        read_only_host: bool = True,
        dry_run: bool = False,
    ) -> None:
        self.image_path = image_path
        self.mount_dir = mount_dir
        self.read_only_host = read_only_host
        self.dry_run = dry_run
        self._lock = threading.RLock()
        self._attached = False

        if self.dry_run:
            self.mount_dir.mkdir(parents=True, exist_ok=True)
            self._attached = True
            log.info("Running in --dry-run mode (files stored in %s)", self.mount_dir)
        else:
            if not self.image_path.exists():
                raise FileNotFoundError(
                    f"USB disk image not found at {self.image_path}. Run setup.sh first."
                )
            self.mount_dir.mkdir(parents=True, exist_ok=True)
            self.attach()

    def _run(self, cmd: list[str], check: bool = True) -> subprocess.CompletedProcess[str]:
        log.debug("exec: %s", " ".join(cmd))
        return subprocess.run(cmd, check=check, text=True, capture_output=True)

    def _is_mounted(self) -> bool:
        res = self._run(["mountpoint", "-q", str(self.mount_dir)], check=False)
        return res.returncode == 0

    def _mount_local(self) -> None:
        if self._is_mounted():
            return
        offset = detect_mbr_partition_offset(self.image_path)
        opts = f"loop,offset={offset},umask=000" if offset > 0 else "loop,umask=000"
        self._run(["mount", "-t", "vfat", "-o", opts, str(self.image_path), str(self.mount_dir)])

    def _unmount_local(self) -> None:
        if not self._is_mounted():
            return
        self._run(["sync"], check=False)
        self._run(["umount", str(self.mount_dir)])

    def detach(self) -> None:
        with self._lock:
            if self.dry_run:
                self._attached = False
                return
            self._run(["modprobe", "-r", "g_mass_storage"], check=False)
            self._attached = False
            # Brief settle delay so Brother's USB host registers disconnect.
            time.sleep(0.4)

    def attach(self) -> None:
        with self._lock:
            if self.dry_run:
                self._attached = True
                return
            self._unmount_local()
            # Ensure clean reload if already loaded.
            self._run(["modprobe", "-r", "g_mass_storage"], check=False)
            time.sleep(0.25)
            ro_val = "1" if self.read_only_host else "0"
            self._run(
                [
                    "modprobe",
                    "g_mass_storage",
                    f"file={self.image_path}",
                    "stall=0",
                    "removable=1",
                    f"ro={ro_val}",
                    "idVendor=0x0781",
                    "idProduct=0x5567",
                    "iManufacturer=Eatstitch",
                    "iProduct=BrotherWiFiUSB",
                    "iSerialNumber=EATSTITCH001",
                ]
            )
            self._attached = True

    def _scan_dir(self) -> list[dict[str, Any]]:
        entries: list[dict[str, Any]] = []
        for p in sorted(self.mount_dir.iterdir(), key=lambda x: x.name.lower()):
            if not p.is_file():
                continue
            if p.suffix.lower() not in ALLOWED_EXTENSIONS:
                continue
            st = p.stat()
            entries.append(
                {
                    "name": p.name,
                    "size": st.st_size,
                    "mtime": int(st.st_mtime),
                }
            )
        return entries

    def list_files(self) -> list[dict[str, Any]]:
        with self._lock:
            if self.dry_run:
                return self._scan_dir()
            # Read-only peek doesn't need to disturb Brother if ro=1,
            # but we unmount immediately after reading to keep state clean.
            offset = detect_mbr_partition_offset(self.image_path)
            opts = f"loop,ro,offset={offset}" if offset > 0 else "loop,ro"
            self._run(
                ["mount", "-t", "vfat", "-o", opts, str(self.image_path), str(self.mount_dir)]
            )
            try:
                return self._scan_dir()
            finally:
                self._unmount_local()

    def write_file(self, filename: str, payload: bytes) -> dict[str, Any]:
        safe_name = sanitize_brother_filename(filename)
        with self._lock:
            if self.dry_run:
                dest = self.mount_dir / safe_name
                dest.write_bytes(payload)
                return {"name": safe_name, "size": len(payload)}

            self.detach()
            try:
                self._mount_local()
                try:
                    dest = self.mount_dir / safe_name
                    dest.write_bytes(payload)
                finally:
                    self._unmount_local()
            finally:
                self.attach()
            log.info("Wrote %s (%d bytes) and re-attached USB gadget", safe_name, len(payload))
            return {"name": safe_name, "size": len(payload)}

    def delete_file(self, filename: str) -> str:
        safe_name = sanitize_brother_filename(filename)
        with self._lock:
            if self.dry_run:
                target = self.mount_dir / safe_name
                if not target.exists():
                    raise FileNotFoundError(safe_name)
                target.unlink()
                return safe_name

            self.detach()
            try:
                self._mount_local()
                try:
                    target = self.mount_dir / safe_name
                    if not target.exists():
                        raise FileNotFoundError(safe_name)
                    target.unlink()
                finally:
                    self._unmount_local()
            finally:
                self.attach()
            log.info("Deleted %s and re-attached USB gadget", safe_name)
            return safe_name

    def remount(self) -> None:
        with self._lock:
            self.detach()
            time.sleep(0.5)
            self.attach()
            log.info("Cycled USB gadget (detach -> re-attach)")

    def status(self) -> dict[str, Any]:
        files = self.list_files()
        return {
            "ok": True,
            "attached": self._attached,
            "read_only_host": self.read_only_host,
            "dry_run": self.dry_run,
            "file_count": len(files),
            "files": files,
        }


def make_handler(gadget: UsbGadgetManager, web_dir: Path | None):
    class BridgeHandler(BaseHTTPRequestHandler):
        protocol_version = "HTTP/1.1"

        def log_message(self, fmt: str, *args: Any) -> None:
            log.info("%s - %s", self.address_string(), fmt % args)

        def _send_cors_headers(self) -> None:
            self.send_header("Access-Control-Allow-Origin", "*")
            self.send_header("Access-Control-Allow-Methods", "GET, POST, DELETE, OPTIONS")
            self.send_header("Access-Control-Allow-Headers", "Content-Type, X-Filename")

        def _send_json(self, code: int, payload: dict[str, Any]) -> None:
            body = json.dumps(payload).encode("utf-8")
            self.send_response(code)
            self._send_cors_headers()
            self.send_header("Content-Type", "application/json; charset=utf-8")
            self.send_header("Content-Length", str(len(body)))
            self.send_header("Cache-Control", "no-store")
            self.end_headers()
            self.wfile.write(body)

        def _send_bytes(self, code: int, data: bytes, content_type: str) -> None:
            self.send_response(code)
            self._send_cors_headers()
            self.send_header("Content-Type", content_type)
            self.send_header("Content-Length", str(len(data)))
            self.end_headers()
            self.wfile.write(data)

        def do_OPTIONS(self) -> None:
            self.send_response(HTTPStatus.NO_CONTENT)
            self._send_cors_headers()
            self.send_header("Content-Length", "0")
            self.end_headers()

        def do_GET(self) -> None:
            parsed = urllib.parse.urlsplit(self.path)
            path = parsed.path

            if path == "/api/status":
                try:
                    self._send_json(HTTPStatus.OK, gadget.status())
                except Exception as exc:
                    log.exception("status failed")
                    self._send_json(HTTPStatus.INTERNAL_SERVER_ERROR, {"error": str(exc)})
                return

            if path == "/api/files":
                try:
                    self._send_json(HTTPStatus.OK, {"files": gadget.list_files()})
                except Exception as exc:
                    log.exception("list_files failed")
                    self._send_json(HTTPStatus.INTERNAL_SERVER_ERROR, {"error": str(exc)})
                return

            # Serve Eatstitch static WebGL2 files if present in web_dir
            if web_dir and web_dir.is_dir():
                rel = posixpath.normpath(urllib.parse.unquote(path)).lstrip("/")
                if not rel or rel == ".":
                    rel = "index.html"
                candidate = (web_dir / rel).resolve()
                if str(candidate).startswith(str(web_dir.resolve())) and candidate.is_file():
                    ctype, _ = mimetypes.guess_type(str(candidate))
                    if candidate.suffix == ".wasm":
                        ctype = "application/wasm"
                    elif not ctype:
                        ctype = "application/octet-stream"
                    self._send_bytes(HTTPStatus.OK, candidate.read_bytes(), ctype)
                    return

            # Built-in fallback upload UI when no WebGL2 build is deployed yet
            if path in ("/", "/index.html"):
                self._send_bytes(
                    HTTPStatus.OK,
                    FALLBACK_HTML.encode("utf-8"),
                    "text/html; charset=utf-8",
                )
                return

            self._send_json(HTTPStatus.NOT_FOUND, {"error": "Not found"})

        def do_POST(self) -> None:
            parsed = urllib.parse.urlsplit(self.path)
            path = parsed.path

            if path == "/api/remount":
                try:
                    gadget.remount()
                    self._send_json(HTTPStatus.OK, {"ok": True})
                except Exception as exc:
                    log.exception("remount failed")
                    self._send_json(HTTPStatus.INTERNAL_SERVER_ERROR, {"error": str(exc)})
                return

            if path == "/api/upload":
                try:
                    length = int(self.headers.get("Content-Length", "0"))
                except ValueError:
                    self._send_json(HTTPStatus.BAD_REQUEST, {"error": "Invalid Content-Length"})
                    return
                if length <= 0 or length > MAX_UPLOAD_BYTES:
                    self._send_json(
                        HTTPStatus.REQUEST_ENTITY_TOO_LARGE
                        if length > MAX_UPLOAD_BYTES
                        else HTTPStatus.BAD_REQUEST,
                        {"error": f"Upload must be between 1 byte and {MAX_UPLOAD_BYTES} bytes"},
                    )
                    return

                raw_body = self.rfile.read(length)
                ctype = self.headers.get("Content-Type", "")
                query = urllib.parse.parse_qs(parsed.query)
                filename = (
                    query.get("name", [None])[0]
                    or self.headers.get("X-Filename")
                    or "design.pes"
                )
                payload = raw_body

                if ctype.lower().startswith("multipart/form-data"):
                    msg_bytes = (
                        f"Content-Type: {ctype}\r\nMIME-Version: 1.0\r\n\r\n".encode("utf-8")
                        + raw_body
                    )
                    msg = email.parser.BytesParser(policy=email.policy.default).parsebytes(
                        msg_bytes
                    )
                    found = False
                    for part in msg.iter_parts():
                        part_name = part.get_filename()
                        if part_name:
                            filename = part_name
                            payload = part.get_payload(decode=True) or b""
                            found = True
                            break
                    if not found:
                        self._send_json(
                            HTTPStatus.BAD_REQUEST,
                            {"error": "No file part found in multipart upload"},
                        )
                        return

                try:
                    result = gadget.write_file(filename, payload)
                    self._send_json(HTTPStatus.OK, {"ok": True, **result})
                except ValueError as exc:
                    self._send_json(HTTPStatus.BAD_REQUEST, {"error": str(exc)})
                except Exception as exc:
                    log.exception("upload failed")
                    self._send_json(HTTPStatus.INTERNAL_SERVER_ERROR, {"error": str(exc)})
                return

            self._send_json(HTTPStatus.NOT_FOUND, {"error": "Not found"})

        def do_DELETE(self) -> None:
            parsed = urllib.parse.urlsplit(self.path)
            prefix = "/api/files/"
            if not parsed.path.startswith(prefix):
                self._send_json(HTTPStatus.NOT_FOUND, {"error": "Not found"})
                return
            filename = urllib.parse.unquote(parsed.path[len(prefix) :])
            try:
                removed = gadget.delete_file(filename)
                self._send_json(HTTPStatus.OK, {"ok": True, "deleted": removed})
            except ValueError as exc:
                self._send_json(HTTPStatus.BAD_REQUEST, {"error": str(exc)})
            except FileNotFoundError:
                self._send_json(HTTPStatus.NOT_FOUND, {"error": "File not found"})
            except Exception as exc:
                log.exception("delete failed")
                self._send_json(HTTPStatus.INTERNAL_SERVER_ERROR, {"error": str(exc)})

    return BridgeHandler


def main() -> int:
    parser = argparse.ArgumentParser(description="Eatstitch Pi Zero Wi-Fi-to-USB Bridge")
    parser.add_argument(
        "--host",
        default=os.environ.get("EATSTITCH_BRIDGE_HOST", "0.0.0.0"),
        help="Bind address (default: 0.0.0.0)",
    )
    parser.add_argument(
        "--port",
        type=int,
        default=int(os.environ.get("EATSTITCH_BRIDGE_PORT", "80")),
        help="HTTP listen port (default: 80)",
    )
    parser.add_argument(
        "--image",
        type=Path,
        default=Path(
            os.environ.get("EATSTITCH_USB_IMAGE", "/var/lib/eatstitch-bridge/usb_disk.img")
        ),
        help="Path to FAT32 virtual USB disk image",
    )
    parser.add_argument(
        "--mount-dir",
        type=Path,
        default=Path(os.environ.get("EATSTITCH_MOUNT_DIR", "/mnt/eatstitch-usb")),
        help="Temporary local mount point for FAT32 image",
    )
    parser.add_argument(
        "--web-dir",
        type=Path,
        default=Path(os.environ.get("EATSTITCH_WEB_DIR", "/var/lib/eatstitch-bridge/web")),
        help="Optional directory containing Eatstitch static WebGL2 files",
    )
    parser.add_argument(
        "--rw",
        action="store_true",
        default=os.environ.get("EATSTITCH_USB_RO", "1") == "0",
        help="Expose virtual USB drive read-write to the Brother machine (default: read-only)",
    )
    parser.add_argument(
        "--dry-run",
        action="store_true",
        help="Do not invoke modprobe/mount; store uploaded files directly in --mount-dir",
    )
    args = parser.parse_args()

    gadget = UsbGadgetManager(
        image_path=args.image,
        mount_dir=args.mount_dir,
        read_only_host=not args.rw,
        dry_run=args.dry_run,
    )
    server = ThreadingHTTPServer((args.host, args.port), make_handler(gadget, args.web_dir))

    def _shutdown(signum: int, _frame: Any) -> None:
        log.info("Received signal %d, shutting down...", signum)
        threading.Thread(target=server.shutdown, daemon=True).start()

    signal.signal(signal.SIGTERM, _shutdown)
    signal.signal(signal.SIGINT, _shutdown)

    log.info(
        "Eatstitch Pi Bridge listening on http://%s:%d (web_dir=%s)",
        args.host,
        args.port,
        args.web_dir,
    )
    try:
        server.serve_forever()
    finally:
        server.server_close()
    return 0


if __name__ == "__main__":
    sys.exit(main())
