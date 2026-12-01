import os

keys = (
    "HTTP_PROXY",
    "HTTPS_PROXY",
    "http_proxy",
    "https_proxy",
    "ALL_PROXY",
    "all_proxy",
    "NO_PROXY",
    "no_proxy",
)
for key in keys:
    value = os.environ.get(key)
    print("%s %s" % (key, "set" if value else "unset"))
