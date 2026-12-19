"""Pinned C2.01 preimages for the card-WAV shutter-sound hook."""
from hashlib import sha256
import struct

BASE = 0x40160000
DATA_VA = 0xA02808000
DATA_OFFSET = 0x5095000
DATA_BYTES = 0x3D9028
STAGE6_SAFE_BEGIN = 0x41800000
STAGE6_SAFE_END = 0x451F9000
STAGE6_DDR_BEGIN = 0xA00000000
STAGE6_DDR_END = 0xA40000000
FX_Z63_PREIMAGE_DEFERRED = 1
FX_Z63_PREIMAGE_HOST_VERIFIED = 2
IMAGE_SHA256 = __import__('os').environ.get('FENESTRA_C201_IMAGE_SHA256', "0000000000000000000000000000000000000000000000000000000000000000")

WINDOWS = (
    ("beep.command", 0x40384700, 0xB0, "fd1f1ede0a80b26976ea1a4139408e508e1e92e6f67513c97b66fcc663e82332"),
    ("beep.dispatch", 0x40E40B2C, 0x98, "f32286c98ec09b9eacaab308a1d948ccd0bdd04cfc5992a1f5dd9ef1523bbf1e"),
    ("shutter.event", 0x40FC8AF0, 0x1D0, "a21245426bddd4bdc1da415edbb1b94c9c7f1301df8ecf31f9fda1304496fc33"),
    ("shutter.play", 0x40FC8CB4, 0xA0, "1ed336b3d8f1bd76e5a1c532ca30bb20bada2d4889ab1bc1e9e80c0f91ef6def"),
    ("shutter.settings", 0x403FF308, 0x34, "e362648b0713972baa9f8da8090d92bfeaec53fe4808b68d6ca66ed60cb7b344"),
    # PCM substitution (shutter_sound_routes.S): audio API with its callers W1/W2/W3
    # and the cut 0x40e407bc, the PCM submit entry, the shutter engine's completion
    # callback the handlers compare against, and the audio pool size/allocate calls.
    ("shs.audio", 0x40E40380, 0x2E0, "2d5ea49295134c15af31897bd8f46898bd47bb8f05d8e582f68624d127be4fa1"),
    ("shs.cut", 0x40E407BC, 0x60, "375bf4f0902eb5cd8ec9869312b4ab3cad73b09154bf92da9f08d4d1c52ed7b8"),
    ("shs.pcm", 0x40D28024, 0x40, "8f70a051bfc6d620b0a042128b9bfff3d23504dd3f44fb04e10d6eeb3c602196"),
    ("shs.engine_done", 0x40F89678, 0x10, "b1b87c5939e38ec0b6b9a28bbaae7c85f67d34c37f76ff82531a11bb90f4d844"),
    ("shs.pool_size", 0x40D32E44, 0x20, "78b52240774fc52a1996df77caf84caf03f73fb18be75b2db8d18fa7bdc2a7b0"),
    ("shs.pool_alloc", 0x40D32D00, 0x20, "f7104117ec5b0562721b34ab1f33e57a167c507d94a1731bdf2210937cec0318"),
    ("sound.menu.page", 0x453014F0, 0x60, "fa76dc67042cfa0476636a89ff0e777c593db7d32cf25b8bb408e6be7440fa28"),
    ("sound.menu.descriptor", 0xA028D68A0, 0x40, "6f2eae03f18a46506b54820d77f6e447344bd87cde52cea06fe1fd1184a80951"),
    ("sound.menu.header", 0x43E36D40, 0x110, "6f46f53e770776547812fdb6547a13bd252df44d8792ca2f475ef4e2ded53ad3"),
    ("sound.menu.rows", 0x43E36E50, 0x108, "aed1ca1f4b9349f922705787840aba6eb2b0039d01fb8f5bbac94345c2c2a7e7"),
    ("sound.menu.events", 0x43E36F58, 0x30, "d3def32791507c04e2d17dca76f089a37151e56cd9a866d5781b32de21df5948"),
    ("sound.menu.type_events", 0x43E76718, 0x200, "5c5b80c1900d90f762b7fed1c9f8222bfdfd1f2aa2ce5bec25cc88f7e44dc892"),
    ("sound.menu.type_rows", 0x43E37444, 0xDC, "282d11150e1334d407b4680a1bc2067346c81c6170af9f5d11e0d2885a41ee30"),
    ("sound.menu.volume_desc", 0xA028D68F0, 0x40, "a9a7877ac9727dfea097ac82569941404332c2c18fb25628b2e51fe146023d41"),
    ("sound.menu.type_desc", 0xA028D6940, 0x40, "fa1a6a93a8d231b6260698adaa9f4ff1d461010e63bb6be56ccc4ca908ee9651"),
    ("sound.menu.beep_desc", 0xA028D6990, 0x40, "3bfa806d9234ef8dd0bd259aa1e2cf05a2fd1f0c2b4cf4012f2250d0cdf5942f"),
    ("sound.menu.volume_rows", 0x43E37164, 0xDC, "fd654fbda134064aeef46161322c01455d8004142eefdd6981261d5c655d93ec"),
    ("sound.menu.beep_rows", 0x43E3769C, 0x84, "f8a446192f60421da452aa0d99057902149266536e179a3332c8774a74896e40"),
    ("sound.text.2014.entry", 0x43352530, 0x8, "d2a4a226348034d8f01760cafa135603a1ec9bd915d79bfce8ec3a1bbd89faf3"),
    ("sound.text.2014.string", 0x433E5074, 0x1A, "2e9b197cd7bf3a48b2b97df8e2348be2d348ddffc788d5e1a5c128eee086870c"),
    ("sound.text.2372.entry", 0x43352AC8, 0x8, "8319876b9672f39c483e3c775b7f796dfded17e83db3ecab8dfedc50894314d8"),
    ("sound.text.2372.string", 0x433E7C82, 0x1A, "a175206503941dff5d17aa45f3fa67e667c034550dda5558a25c3242244abbe8"),
    ("sound.text.2381.entry", 0x43352AEC, 0x8, "cb8094c9748829e7d8a6bf1e17ea58e4a66bd9dba5d21d52b6a87441519d6f36"),
    ("sound.text.2381.string", 0x433E7CE4, 0x8, "90c68ce7d8c57defcb27739c0479aa24e5e5bd293259d7459c97736edf4c3304"),
)

SITES = (
    ("shutter.play", 0x40FC8D24, 0x97F9DF82, 0x40E40B2C, True),
)

# Function-entry routes (link 0): the stock first instruction, the gate that runs
# it itself, and where the gate goes on.
# Function entries the Port patches with a B into the kept cave page SHS_CAVE
# (handler label in shutter_sound/shs_entry.S, and where it resumes).
SHS_CAVE = 0x417FC000
ENTRY_SITES = (
    ("shs.api", 0x40E4043C, 0xF81C0FFE, "shs_api", 0x40E40440),
    ("shs.pcm", 0x40D28024, 0xD10243FF, "shs_pcm", 0x40D28028),
)


def offset(address):
    if DATA_VA <= address < DATA_VA + DATA_BYTES:
        return address - DATA_VA + DATA_OFFSET
    if BASE <= address < BASE + 0x40000000:
        return address - BASE
    raise ValueError(f"C2.01 address {address:#x} is outside the pinned image")


def in_stage6_mapped(address, size):
    if size <= 0:
        return False
    end = address + size
    return ((STAGE6_SAFE_BEGIN <= address and end <= STAGE6_SAFE_END) or
            (STAGE6_DDR_BEGIN <= address and end <= STAGE6_DDR_END))


def window_flags(address, size):
    if in_stage6_mapped(address, size):
        return 0
    return FX_Z63_PREIMAGE_DEFERRED | FX_Z63_PREIMAGE_HOST_VERIFIED


def audit_ranges():
    deferred = []
    for name, address, size, _digest in WINDOWS:
        flags = window_flags(address, size)
        if flags:
            deferred.append({"name": name, "address": f"{address:#x}",
                             "bytes": size, "flags": flags})
    return {
        "safe_rodata_range": [f"{STAGE6_SAFE_BEGIN:#x}", f"{STAGE6_SAFE_END - 1:#x}"],
        "stage6_mapped_code_range": [f"{BASE:#x}", f"{STAGE6_SAFE_BEGIN - 1:#x}"],
        "windows_deferred": deferred,
    }


def branch_target(word, site):
    immediate = word & 0x03FFFFFF
    if immediate & 0x02000000:
        immediate -= 0x04000000
    return (site + (immediate << 2)) & 0xFFFFFFFFFFFFFFFF


def validate(original):
    if sha256(original).hexdigest() != IMAGE_SHA256:
        raise ValueError("C2.01 image SHA-256 differs")
    rows = []
    for name, address, size, expected in WINDOWS:
        start = offset(address)
        if sha256(original[start:start + size]).hexdigest() != expected:
            raise ValueError(f"{name} preimage differs at {address:#x}+{size:#x}")
        rows.append((name, address, size, bytes.fromhex(expected)))
    for name, site, expected, target, link in SITES:
        word = struct.unpack_from("<I", original, offset(site))[0]
        if word != expected or (word >> 26) != (0x25 if link else 0x05) or \
                branch_target(word, site) != target:
            raise ValueError(f"{name} branch differs at {site:#x}")
    for name, site, expected, _gate, _resume in ENTRY_SITES:
        if struct.unpack_from("<I", original, offset(site))[0] != expected:
            raise ValueError(f"{name} entry differs at {site:#x}")
    page = struct.unpack_from("<12Q", original, offset(0x453014F0))
    if (page[0] & 0xFFFFFFFF) != 0x02EF0002 or page[10] != 0xA028D68A0:
        raise ValueError("Camera sounds page object differs")
    desc = struct.unpack_from("<8Q", original, offset(0xA028D68A0))
    if ((desc[0] & 0xFFFFFFFF) != 0x80001002 or desc[1] != 0x43E36D40 or
            desc[2] != 0x43E36E50 or desc[3] != 0x43E36F58 or
            (desc[4] & 0xFFFF) != 6):
        raise ValueError("Camera sounds descriptor differs")
    for tid, expected in ((2014, "Camera sounds"), (2372, "Shutter sound"),
                          (2381, "Beep")):
        start, end = struct.unpack_from("<2I", original, offset(0x43352530) - 2014 * 4 + tid * 4)
        text = original[0x3269468 + start:0x3269468 + end].decode("utf-16le")
        if text != expected:
            raise ValueError(f"sound text {tid} differs")
    return rows


def assembly_rows(rows):
    lines = [".p2align 3", ".global fx_z63_wav_shutter_preimages",
             "fx_z63_wav_shutter_preimages:"]
    for _name, address, size, expected in rows:
        flags = window_flags(address, size)
        lines.append(f".quad {address:#x}")
        lines.append(f".word {size:#x},{flags:#x}")
        lines.append(".byte " + ",".join(str(byte) for byte in expected))
    lines.extend((".quad 0", ".word 0,0", ".byte " + ",".join("0" for _ in range(32))))
    return lines
