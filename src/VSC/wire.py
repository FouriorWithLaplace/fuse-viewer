"""Length-prefixed typed values for the local worker."""
import struct


def read_value(stream):
    def take(size):
        data = stream.read(size)
        if len(data) != size:
            raise EOFError("Incomplete VSC request")
        return data

    def size():
        return struct.unpack("<I", take(4))[0]

    tag = take(1)
    if tag == b"n":
        return None
    if tag in (b"t", b"f"):
        return tag == b"t"
    if tag in (b"i", b"u", b"d"):
        return struct.unpack({b"i": "<q", b"u": "<Q", b"d": "<d"}[tag], take(8))[0]
    if tag == b"s":
        return take(size()).decode()
    if tag == b"a":
        return [read_value(stream) for _ in range(size())]
    if tag == b"o":
        return {read_value(stream): read_value(stream) for _ in range(size())}
    raise ValueError("Unknown VSC value tag")


def write_value(stream, value):
    if value is None:
        stream.write(b"n")
    elif type(value) is bool:
        stream.write(b"t" if value else b"f")
    elif type(value) is int:
        stream.write(b"i" + struct.pack("<q", value) if value < 2**63 else b"u" + struct.pack("<Q", value))
    elif type(value) is float:
        stream.write(b"d" + struct.pack("<d", value))
    elif isinstance(value, str):
        encoded = value.encode()
        stream.write(b"s" + struct.pack("<I", len(encoded)) + encoded)
    elif isinstance(value, dict):
        stream.write(b"o" + struct.pack("<I", len(value)))
        for key, item in value.items():
            write_value(stream, key)
            write_value(stream, item)
    elif isinstance(value, (list, tuple)):
        stream.write(b"a" + struct.pack("<I", len(value)))
        for item in value:
            write_value(stream, item)
    else:
        raise TypeError(f"Unsupported VSC value: {type(value).__name__}")
