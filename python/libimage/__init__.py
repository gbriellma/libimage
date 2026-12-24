"""Python bindings of libimage. The image part needs NumPy; it loads on first use."""


def __getattr__(name):
    if name == "LibImage":
        from .image import LibImage
        return LibImage
    raise AttributeError(f"module {__name__!r} has no attribute {name!r}")
