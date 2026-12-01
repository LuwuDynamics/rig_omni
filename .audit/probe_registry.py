import os
import urllib.request

no_proxy = os.environ.get("NO_PROXY", "") + os.environ.get("no_proxy", "")
print("no_proxy mentions espressif", "espressif" in no_proxy.lower())

for key in ("HTTP_PROXY", "HTTPS_PROXY", "http_proxy", "https_proxy", "ALL_PROXY", "all_proxy"):
    os.environ.pop(key, None)

url = "https://components-file.espressif.com/components/78/esp-ml307.json"
try:
    with urllib.request.urlopen(url, timeout=30) as response:
        body = response.read(120)
        print("status", response.status, "bytes", len(body))
except Exception as exc:
    print(type(exc).__name__, str(exc)[:200])
