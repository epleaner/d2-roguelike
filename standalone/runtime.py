"""Runtime detection shared by the launcher and release client."""
import os


def is_wine() -> bool:
    if os.name != "nt":
        return False
    import ctypes
    return hasattr(ctypes.windll.ntdll, "wine_get_version")
