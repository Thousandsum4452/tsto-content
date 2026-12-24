"""fake_ea.py ROOT PORT -- a stand-in for EA's content server, for tests/test_dl.c.

Makes ROOT/server (what the server has: a master index, per-version indexes in EA's format, packages of
random bytes), ROOT/card (a memory card with a few files already on it, one of them damaged) and
ROOT/expect_*.txt (which packages each choice should list), then serves ROOT/server over HTTP with
Content-Length and Content-MD5 as EA's server does. Prints READY when it listens. Nothing here is EA's.
"""
import base64, hashlib, http.server, io, os, random, socketserver, sys, threading, time, zipfile

ROOT, PORT = sys.argv[1], int(sys.argv[2])
SRV, CARD = os.path.join(ROOT, "server"), os.path.join(ROOT, "card")
BASE = "/netstorage/gameasset/direct/simpsons/"
rng = random.Random(3)


def zbytes(size, name="0", text=None):
    b = io.BytesIO()
    with zipfile.ZipFile(b, "w", zipfile.ZIP_DEFLATED if text else zipfile.ZIP_STORED) as z:
        z.writestr(name, text if text is not None else os.urandom(size))
    return b.getvalue()


def put(root, rel, data):
    p = os.path.join(root, *rel.split("/"))
    os.makedirs(os.path.dirname(p), exist_ok=True)
    open(p, "wb").write(data)


LANGS = ["all", "en", "fr", "de", ""]
TIERS = ["all", "ipad3", "iphone", "100", "50", "25", "retina", "wav", "mp3", "caf"]
PLATFORMS = ["all", "android", "ios"]
VERSIONS = ["4.0.0", "4.69.0", "4.69.5", "4.70.0"]
packs = {}          # rel -> (platform, tier, minv, lang, index)
index_names = {
    "DLCIndex-v4_69_TEST_PATCH2-r1-AAAA.zip": "v469",
    "DLCIndex-v4_69_TEST_PATCH1-r1-BBBB.zip": "v469",
    "DLCIndex-v4_10_OLD-r9-CCCC.zip": "old",
    "DLCIndex-v4_69_GONE-r1-DDDD.zip": "missing",       # listed, not on the server
}
xmls = {n: [] for n in index_names}
k = 0
for name, kind in index_names.items():
    if kind == "missing":
        continue
    for i in range(70 if kind == "v469" else 12):
        k += 1
        plat, tier, minv, lang = rng.choice(PLATFORMS), rng.choice(TIERS), rng.choice(VERSIONS), rng.choice(LANGS)
        group = "4_%d_Group%d_H%04d" % (69 if kind == "v469" else 10, i % 6, i % 6)
        fname = "pkg%d-%s-r1-%s.zip" % (k, tier, lang or "x")   # NAME-TIER-r<rev>-CODE, like EA
        rel = group + "/" + fname
        data = zbytes(rng.randint(500, 30000))
        put(SRV, rel, data)
        packs[rel] = (plat, tier, minv, lang, name)
        lang_el = '\n    <Language val="%s" />' % lang if lang != "" else ""
        xmls[name].append('  <Package platform="%s" minVersion="%s" tier="%s" xml="x" type="dlc" ignore="false" unzip="true">\n'
                          '    <LocalDir name="%s" />\n    <FileSize val="%d" />\n    <UncompressedFileSize val="1" />\n'
                          '    <IndexFileCRC val="1" />\n    <IndexFileSig val="s" />\n    <Version val="1" />\n'
                          '    <FileName val="%s:%s" />%s\n  </Package>\n'
                          % (plat, minv, tier, group, (len(data) + 1023) // 1024, group, fname, lang_el))
# the same package listed by two indexes is fetched once
dup = next(r for r, v in packs.items() if v[4] == "DLCIndex-v4_69_TEST_PATCH2-r1-AAAA.zip")
p = packs[dup]
xmls["DLCIndex-v4_69_TEST_PATCH1-r1-BBBB.zip"].append(
    '  <Package platform="%s" minVersion="%s" tier="%s">\n    <FileName val="%s" />\n    <Language val="%s" />\n'
    '    <FileSize val="1" />\n  </Package>\n' % (p[0], p[2], p[1], dup.replace("/", ":"), p[3] or "all"))
# a package the index names but the server lacks
xmls["DLCIndex-v4_69_TEST_PATCH2-r1-AAAA.zip"].append(
    '  <Package platform="all" minVersion="4.0.0" tier="all">\n    <FileName val="4_69_Lost_H9:lost-r1.zip" />\n'
    '    <Language val="all" />\n    <FileSize val="3" />\n  </Package>\n')
packs["4_69_Lost_H9/lost-r1.zip"] = ("all", "all", "4.0.0", "all", "DLCIndex-v4_69_TEST_PATCH2-r1-AAAA.zip")

for name, items in xmls.items():
    if index_names[name] == "missing":
        continue
    put(SRV, "dlc/" + name, zbytes(0, name.replace(".zip", ".xml"),
                                   '<?xml version="1.0" encoding="UTF-8"?>\n<DlcIndex>\n' + "".join(items) + "</DlcIndex>\n"))
master = '<?xml version="1.0"?>\n<MasterDLCIndex>\n' + "".join(
    '  <IndexFile index="dlc:%s" />\n' % n for n in index_names) + "</MasterDLCIndex>\n"
put(SRV, "dlc/DLCIndex.zip", zbytes(0, "DLCIndex.xml", master))


def ver(s):
    return tuple(int(x) for x in s.split("."))


def wanted(full, langs, rel, extra=()):
    plat, tier, minv, lang, idx = packs[rel]
    if index_names[idx] == "missing":
        return False
    if not full and "v4_69" not in idx:
        return False
    if not (lang in ("", "all") or langs is None or lang in langs):
        return False
    if not full and not (plat in ("all", "android") and tier in ("all", "iphone", "25", "wav") + tuple(extra) and ver(minv) <= (4, 69, 5)):
        return False
    return True


for tag, full, langs in [("lite_en", False, ["en"]), ("lite_fr_de", False, ["fr", "de"]), ("full_all", True, None),
                         ("full_en", True, ["en"])]:
    sel = sorted(r for r in packs if wanted(full, langs, r))
    open(os.path.join(ROOT, "expect_%s.txt" % tag), "w").write("".join(s + "\n" for s in sel))
# as a script says: every version and platform, these languages and sizes
sel = sorted(r for r in packs if index_names[packs[r][4]] != "missing" and packs[r][3] in ("", "all", "de") and packs[r][1] in ("all", "100"))
open(os.path.join(ROOT, "expect_script.txt"), "w").write("".join(s + "\n" for s in sel))
# the script on the card, as people have it
os.makedirs(CARD, exist_ok=True)
open(os.path.join(CARD, "downloadDlcs.py"), "w", newline="\r\n").write('''import os
OUT_DIR = "./dlc"  # a folder
LANGUAGE = [
        "all",
        "de",
]  # en,fr
TIER = ["all", "100"]  # 25,50
ALL_LANGUAGES = False    # every one
ALL_TIERS = False
BASE_URL = "http://127.0.0.1:%d%s"
if __name__ == "__main__":
    print(BASE_URL + "dlc/DLCIndex.zip")
''' % (PORT, BASE))
# Lite in English with the "retina" size learned from the game's list
sel = sorted(r for r in packs if wanted(False, ["en"], r, ("retina",)))
open(os.path.join(ROOT, "expect_lite_en_retina.txt"), "w").write("".join(s + "\n" for s in sel))
retina = [r for r in sorted(packs) if packs[r][1] == "retina" and wanted(False, ["en"], r, ("retina",))]
open(os.path.join(ROOT, "retina_one.txt"), "w").write(retina[0] + "\n")

# The card: one wanted package already there, one damaged (zeros), an empty placeholder
lite = [r for r in sorted(packs) if wanted(False, ["en"], r) and "Lost" not in r]
put(CARD, "dlc/" + lite[0], open(os.path.join(SRV, *lite[0].split("/")), "rb").read())
put(CARD, "dlc/" + lite[1], b"\0" * 2000)
put(CARD, "dlc/" + lite[2], b"")
open(os.path.join(ROOT, "card_had.txt"), "w").write(lite[0] + "\n")
# a big one for the stop test
put(SRV, "Big_H1/big.zip", zbytes(6 * 1024 * 1024))

lock = threading.Lock()


class H(http.server.BaseHTTPRequestHandler):
    protocol_version = "HTTP/1.1"

    def log_message(self, *a):
        pass

    def do_GET(self):
        with lock, open(os.path.join(ROOT, "requests.log"), "a") as f:
            f.write(self.path + "\n")
        rel = self.path[len(BASE):] if self.path.startswith(BASE) else ""
        p = os.path.join(SRV, *rel.split("/")) if rel and ".." not in rel else ""
        if not p or not os.path.isfile(p):
            self.send_response(404); self.send_header("Content-Length", "9"); self.send_header("Connection", "close")
            self.end_headers(); self.wfile.write(b"not found"); return
        data = open(p, "rb").read()
        self.send_response(200)
        self.send_header("Content-Length", str(len(data)))
        self.send_header("Content-MD5", base64.b64encode(hashlib.md5(data).digest()).decode())
        self.send_header("Connection", "close")
        self.end_headers()
        try:
            for i in range(0, len(data), 65536):
                self.wfile.write(data[i:i + 65536])
                if "big" in rel:
                    time.sleep(0.05)
        except (BrokenPipeError, ConnectionResetError):
            pass


class S(socketserver.ThreadingMixIn, http.server.HTTPServer):
    daemon_threads = True
    allow_reuse_address = True


srv = S(("127.0.0.1", PORT), H)
print("READY", flush=True)
srv.serve_forever()
