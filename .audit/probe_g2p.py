import importlib.util
import sys

print("python", sys.version)
print("g2p_en", importlib.util.find_spec("g2p_en") is not None)
