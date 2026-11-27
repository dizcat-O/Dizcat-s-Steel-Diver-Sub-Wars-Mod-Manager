"""Vitei LMXB binary XML (.bxml) codec: parse to a tree, serialize back (byte-exact for the files of Steel Diver: Sub Wars).

Layout (reverse engineered, see docs/GAME_DATA.md):
  header   'LMXB' | u32 version(1) | u32 offset of the document node (0x0C)
  node     20 bytes: parent, next sibling, first child, attribute count, attribute table offset (offsets are absolute)
  attr     24 bytes: type, crc32(name), name offset, name length (incl. NUL), value offset, value length
           type 1 = element tag (first attribute: its *name* is the tag name, value empty)
           type 2 = binary blob, 3 = string (incl. NUL), 5 = int32 array, 7 = float32 array
  order    document node, then all nodes in pre-order, then the attribute tables in the same order, then the string pool
           (for every attribute: its name, then its value; each item 4-byte aligned, empty values take no space).
"""
import struct
import zlib

MAGIC = b"LMXB"
T_TAG, T_BLOB, T_STR, T_INT, T_FLOAT = 1, 2, 3, 5, 7


class Node:
    __slots__ = ("attrs", "children")

    def __init__(self):
        self.attrs = []        # list of (type, name:str, value:bytes); first one has type 1 (tag) for real elements
        self.children = []

    @property
    def tag(self):
        return self.attrs[0][1] if self.attrs and self.attrs[0][0] == T_TAG else ""


class Document:
    def __init__(self):
        self.doc_attrs = []    # attributes of the document node
        self.roots = []        # top level elements
        self.version = 1


def _cstr(b, off, n):
    return b[off:off + max(n - 1, 0)].decode("utf-8", "surrogateescape")


def parse(b: bytes) -> Document:
    if b[:4] != MAGIC:
        raise ValueError("not an LMXB file")
    doc = Document()
    doc.version = struct.unpack_from("<I", b, 4)[0]
    doc_off = struct.unpack_from("<I", b, 8)[0]

    def read_attrs(off):
        _, _, _, na, ao = struct.unpack_from("<5I", b, off)
        out = []
        for i in range(na):
            t, _h, no, nl, vo, vl = struct.unpack_from("<6I", b, ao + i * 24)
            out.append((t, _cstr(b, no, nl), bytes(b[vo:vo + vl])))
        return out

    def read_chain(off):
        nodes = []
        while off:
            _, nxt, child, _, _ = struct.unpack_from("<5I", b, off)
            n = Node()
            n.attrs = read_attrs(off)
            if child:
                n.children = read_chain(child)
            nodes.append(n)
            off = nxt
        return nodes

    _, _, first, _, _ = struct.unpack_from("<5I", b, doc_off)
    doc.doc_attrs = read_attrs(doc_off)
    doc.roots = read_chain(first)
    return doc


def _align4(n):
    return (n + 3) & ~3


def _align_to(n, a):
    return (n + a - 1) // a * a


def serialize(doc: Document) -> bytes:
    # 1. flatten nodes in pre-order (document node first)
    flat = []                                   # (node-like, parent_index)

    class _Doc:
        attrs = doc.doc_attrs
        children = doc.roots

    flat.append((_Doc, -1))

    def walk(nodes, parent):
        for n in nodes:
            flat.append((n, parent))
            idx = len(flat) - 1
            walk(n.children, idx)

    walk(doc.roots, 0)
    count = len(flat)
    node_off = [0x0C + 20 * i for i in range(count)]
    # sibling / child links
    nxt = [0] * count
    first = [0] * count
    last_child = {}
    for i in range(1, count):
        p = flat[i][1]
        if p in last_child:
            nxt[last_child[p]] = node_off[i]
        else:
            first[p] = node_off[i]
        last_child[p] = i
    # 2. attribute tables
    attr_off = []
    pos = 0x0C + 20 * count
    for n, _ in flat:
        attr_off.append(pos)
        pos += 24 * len(n.attrs)
    # 3. string pool
    pool = bytearray()
    seen = {}                                # items that need no padding are shared when identical

    def put(data):
        """Offset of data in the pool, appending it (4-byte aligned) unless an identical unpadded item exists."""
        if len(data) % 4 == 0 and data in seen:
            return seen[data]
        off = pool_base + len(pool)
        if len(data) % 4 == 0:
            seen[data] = off
        pool.extend(data + b"\0" * (_align4(len(data)) - len(data)))
        return off

    has_blob = any(t == T_BLOB and v for n, _ in flat for t, _, v in n.attrs)
    pool_base = _align_to(pos, 128) if has_blob else pos     # files carrying a blob start the pool on a 128 byte boundary
    zero4 = [pool_base]                                      # offset of the latest all-zero word in the pool
    attr_rows = []
    for n, _ in flat:
        rows = []
        for t, name, val in n.attrs:
            nb = name.encode("utf-8", "surrogateescape") + b"\0"
            noff = put(nb)
            if not val:
                voff = pool_base                     # empty values point at the start of the pool
            elif t in (T_INT, T_FLOAT) and len(val) == 4 and not any(val):
                voff = zero4[0]                      # a zero word reuses the latest all-zero word (e.g. a padded empty string)
            elif t == T_STR and val == b"\0":
                voff = pool_base + len(pool)         # empty strings are stored, and remembered as the latest zero word
                zero4[0] = voff
                pool.extend(bytes(4))
            elif t == T_BLOB:
                pool.extend(bytes(_align_to(pool_base + len(pool), 128) - (pool_base + len(pool))))    # blobs are 128 byte aligned
                voff = pool_base + len(pool)
                pool.extend(val + bytes(_align4(len(val)) - len(val)))
            else:
                voff = put(val)
            rows.append((t, zlib.crc32(nb[:-1]) & 0xFFFFFFFF, noff, len(nb), voff, len(val)))
        attr_rows.append(rows)
    out = bytearray()
    out += MAGIC + struct.pack("<II", doc.version, 0x0C)
    for i in range(count):
        parent = 0 if flat[i][1] < 0 else node_off[flat[i][1]]
        out += struct.pack("<5I", parent, nxt[i], first[i], len(flat[i][0].attrs), attr_off[i])
    for rows in attr_rows:
        for r in rows:
            out += struct.pack("<6I", *r)
    out += bytes(pool_base - len(out))              # padding up to the pool
    out += pool
    return bytes(out)


# ---------------------------------------------------------------- typed values
def decode_value(t, v):
    """Human readable form of an attribute value."""
    if t == T_STR:
        return v[:-1].decode("utf-8", "surrogateescape") if v.endswith(b"\0") else v.decode("utf-8", "surrogateescape")
    if t == T_INT:
        return " ".join(str(x) for x in struct.unpack(f"<{len(v) // 4}i", v))
    if t == T_FLOAT:
        return " ".join(format(x, ".9g") for x in struct.unpack(f"<{len(v) // 4}f", v))
    return v.hex()


def encode_value(t, s):
    if t == T_STR:
        return s.encode("utf-8", "surrogateescape") + b"\0"
    if t == T_INT:
        xs = [int(x) for x in s.split()]
        return struct.pack(f"<{len(xs)}i", *xs)
    if t == T_FLOAT:
        xs = [float(x) for x in s.split()]
        return struct.pack(f"<{len(xs)}f", *xs)
    return bytes.fromhex(s)
