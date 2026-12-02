"""PS5: upload one file to the console over FTP (the eboot after a build, a settings file, ...).

    python ps5/tools/upload.py SRC DEST
    e.g. upload.py //wsl.localhost/Debian/home/renan/ps5-m3/dist/PPSA99203/eboot.bin /data/homebrew/PPSA99203/eboot.bin

The console: PS5_HOST (default 192.168.1.177) and FTP_PORT (default 2121, the console's ftpsrv). The file goes to a
hidden name first and is renamed when whole (as PS5_Vulkan's deploy-title-folder.py, whose own upload() joins the
paths with Windows separators when run on Windows). Exit 0 only if the stored size equals the local one, or, for a
signed eboot (a SELF, as ps5/tools/link.sh makes), if the console stored it unwrapped as an ELF: the console's ftpsrv
does that on upload (2026-12-02: a 181,718,141-byte SELF stored as a 182,828,160-byte ELF).

From Git Bash, run it with MSYS_NO_PATHCONV=1, or /data/... becomes a Windows path.
"""
import os
import posixpath
import sys
import time
from ftplib import FTP, error_perm, error_reply

src, dest = sys.argv[1], sys.argv[2]
host = os.environ.get("PS5_HOST", "192.168.1.177")
port = int(os.environ.get("FTP_PORT", "2121"))
size = os.path.getsize(src)
folder, name = posixpath.split(dest)
temporary = posixpath.join(folder, "." + name + ".upload")
t = time.time()
with FTP() as ftp:
    ftp.connect(host, port, timeout=60)
    ftp.login("anonymous", "")
    ftp.voidcmd("TYPE I")
    with open(src, "rb") as source:
        ftp.storbinary(f"STOR {temporary}", source, blocksize=1 << 20)
    try:  # ftpsrv answers a deletion with 226, which ftplib calls an error: any 2xx is a success
        ftp.sendcmd(f"DELE {dest}")
    except error_perm:
        pass
    except error_reply as reply:
        if not str(reply).startswith("2"):
            raise
    ftp.rename(temporary, dest)
    stored = ftp.size(dest)
    with open(src, "rb") as source:
        local_magic = source.read(4)
    unwrapped = False
    if stored != size and local_magic == bytes.fromhex("4f153d1d"):
        data = ftp.transfercmd(f"RETR {dest}")
        unwrapped = data.recv(4) == bytes.fromhex("7f454c46")
        data.close()
        try:  # the transfer was cut short on purpose: ftpsrv answers 550 Broken pipe
            ftp.voidresp()
        except error_perm:
            pass
dt = max(time.time() - t, 0.001)
note = " (a SELF stored as an ELF)" if unwrapped else ""
print(f"{dest}: {stored:,} bytes of {size:,}{note} in {dt:.0f} s ({size / dt / 2**20:.1f} MiB/s)")
sys.exit(0 if stored == size or unwrapped else 1)
