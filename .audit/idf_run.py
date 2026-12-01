import os
import subprocess
import sys

for key in (
    "HTTP_PROXY",
    "HTTPS_PROXY",
    "http_proxy",
    "https_proxy",
    "ALL_PROXY",
    "all_proxy",
):
    os.environ.pop(key, None)

cmd = [
    r"C:\Espressif\tools\python\v5.5.3\venv\Scripts\python.exe",
    r"F:\Espressif\v5.5.3\esp-idf\tools\idf.py",
]
cmd.extend(sys.argv[1:])
raise SystemExit(subprocess.call(cmd))
