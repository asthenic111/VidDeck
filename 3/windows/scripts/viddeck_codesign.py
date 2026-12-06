"""Authenticode signing for VidDeck release files (VidDeck 1.35.0).

The certificate is a Certum cloud code-signing certificate: it is visible in
the Windows certificate store only while SimplySign Desktop is logged in.
Give its SHA-1 thumbprint with --sign-thumbprint or VIDDECK_SIGN_THUMBPRINT.
"""

from __future__ import annotations

import os
from pathlib import Path
import struct
import subprocess

TIMESTAMP_URL = "http://time.certum.pl"


def thumbprint_from(value: str | None) -> str:
    return (value or os.environ.get("VIDDECK_SIGN_THUMBPRINT", "")).replace(" ", "").strip()


def find_signtool() -> Path:
    kits = Path(os.environ.get("ProgramFiles(x86)", r"C:\Program Files (x86)")) / "Windows Kits/10/bin"
    candidates = sorted(kits.glob("10.*/x64/signtool.exe"), reverse=True)
    if not candidates:
        raise RuntimeError("signtool.exe not found (Windows SDK)")
    return candidates[0]


def sign_command(thumbprint: str, description: str) -> str:
    """signtool command line for Inno Setup's SignTool ($f = the file)."""
    # Quotes as $q: the whole /S argument reaches ISCC as one quoted value.
    return (f'$q{find_signtool()}$q sign /sha1 {thumbprint} /fd sha256 /tr {TIMESTAMP_URL} '
            f'/td sha256 /d $q{description}$q $f')


def verify_files(files: list[Path]) -> None:
    signtool = find_signtool()
    result = subprocess.run([str(signtool), "verify", "/pa", *[str(path) for path in files]],
                            capture_output=True, text=True, errors="replace")
    if result.returncode:
        raise RuntimeError("Signature check failed:\n"
                           f"{result.stdout[-2000:]}\n{result.stderr[-2000:]}")


def has_embedded_signature(path: Path) -> bool:
    """True when the PE file carries an Authenticode certificate table."""
    with path.open("rb") as stream:
        data = stream.read(4096)
    if data[:2] != b"MZ" or len(data) < 64:
        raise RuntimeError(f"Not a PE file: {path}")
    offset = struct.unpack_from("<I", data, 0x3C)[0]
    if data[offset:offset + 4] != b"PE\0\0":
        raise RuntimeError(f"Not a PE file: {path}")
    optional = offset + 24
    magic = struct.unpack_from("<H", data, optional)[0]
    directories = optional + (112 if magic == 0x20B else 96)
    # Data directory 4 = certificate table (file offset, size).
    _, size = struct.unpack_from("<II", data, directories + 4 * 8)
    return size > 0


def pe_files(root: Path) -> list[Path]:
    return sorted(path for path in root.rglob("*")
                  if path.is_file() and path.suffix.lower() in (".dll", ".exe"))


def unsigned_pe_files(root: Path) -> list[Path]:
    """VidDeck 1.35.3: Smart App Control (Windows 11) refuses to load an
    unsigned DLL (0xc0e90002), so every unsigned binary of the payload is
    signed, the bundled GStreamer runtime included."""
    return [path for path in pe_files(root) if not has_embedded_signature(path)]


def sign_files(files: list[Path], thumbprint: str, description: str = "VidDeck") -> None:
    if not files:
        return
    signtool = find_signtool()
    # Small batches: a long command line and one timestamp failure would
    # otherwise cost the whole run. One retry per batch for the timestamp server.
    for start in range(0, len(files), 16):
        batch = files[start:start + 16]
        command = [str(signtool), "sign", "/sha1", thumbprint, "/fd", "sha256",
                   "/tr", TIMESTAMP_URL, "/td", "sha256", "/d", description,
                   *[str(path) for path in batch]]
        for attempt in range(2):
            result = subprocess.run(command, capture_output=True, text=True, errors="replace")
            if not result.returncode:
                break
            # Files signed in a failed run would be signed twice on retry.
            batch = [path for path in batch if not has_embedded_signature(path)]
            command = command[:command.index(description) + 1] + [str(path) for path in batch]
            if not batch:
                break
        else:
            raise RuntimeError("Signing failed (is SimplySign Desktop logged in?):\n"
                               f"{result.stdout[-2000:]}\n{result.stderr[-2000:]}")
    verify_files(files)
