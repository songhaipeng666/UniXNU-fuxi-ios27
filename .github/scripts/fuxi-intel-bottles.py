#!/usr/bin/env python3
"""Install prebuilt Intel (x86_64) Homebrew bottles on macos-15-intel.

Homebrew moved Intel macOS to Tier 3 in September 2026 and stopped publishing
x86_64 bottles. Plain `brew install` now falls back to compiling from source
(llvm 23 alone takes 3h16m, cmake 15m+, z3 18m+), which cannot fit CI step
timeouts.

`rdawebb/brewery-bottles` publishes the Intel Sequoia gap as standard Homebrew
bottles in GHCR OCI layout, with a sha256 index at
https://rdawebb.github.io/brewery-bottles/index.json.

Homebrew natively supports installing a local bottle tarball via
Formulary::FromBottleLoader: it reads the formula embedded in
`<name>/<version>/.brew/<name>.rb`, sets `formula.local_bottle_path`, and
 pours the keg without touching the core tap or downloading anything else.
So downloading + sha256-verifying the bottles and passing their local paths to
`brew install` gives an exact-version, zero-compile install.
"""

import argparse
import hashlib
import json
import os
import re
import subprocess
import sys
import time
import urllib.error
import urllib.request

DEFAULT_INDEX = "https://rdawebb.github.io/brewery-bottles/index.json"
GHCR_ANON_BEARER = "Bearer QQ=="  # GitHub Packages anonymous read marker
INTELBREW_RAW = "https://raw.githubusercontent.com/d4rkwyng/intelbrew-core/main/Formula"
INTELBREW_RELEASE = "https://api.github.com/repos/d4rkwyng/intelbrew-core/releases/tags"

# Dependencies before dependents (only names present in --only are used).
# python@3.15 3.15.3 links _ssl against openssl@4 (libssl.4.dylib), not
# openssl@3; installing only openssl@3 leaves urllib without HTTPS support
# ("unknown url type: https") during ipsw fetch. Keep openssl@3 too because
# Homebrew's own curl needs libssl.3.dylib.
TOPO = [
    "openssl@3", "openssl@4", "mpdecimal", "sqlite", "xz", "lz4",
    "ncurses", "readline", "libffi", "zstd", "z3",
    "python@3.15", "pkgconf", "ninja", "cmake", "shaderc", "rustup",
    "llvm",
]

# Formulae required by .github/workflows/package.yml that brewery covers.
# lld is intentionally NOT here: brewery's lld 23.1.7 does not match its
# llvm 23.1.8 and EDK II CLANGPDB rejects the mismatch at the very end of
# the build. Intelbrew's lld 23.1.8 (same llvmorg-23.1.8 tag) is used instead.
WORKFLOW_CORE = [
    "openssl@3", "openssl@4", "mpdecimal", "sqlite", "xz", "lz4",
    "python@3.15", "z3", "readline", "zstd", "cmake", "ninja", "pkgconf",
    "shaderc", "rustup", "llvm",
]

# Small remaining formulae that brewery does not cover but Intelbrew publishes
# as Intel Sonoma bottles (macOS 15 pours Sonoma x86_64 bottles fine).
# lld 23.1.8 must match llvm 23.1.8 for EDK II CLANGPDB.
INTELBREW_TOPO = ["lld", "mtools", "spirv-tools", "glslang"]
INTELBREW_DEFAULT = "lld"


def formula_path(name):
    parts = name.split("@")
    return "/".join(parts[:-1]) + "/" + parts[-1] + ".rb" if len(parts) > 1 else \
        name[0] + "/" + name + ".rb"


def probe(url, timeout=30):
    """Lightweight HEAD check on a release asset; does not use GitHub API quota."""
    req = urllib.request.Request(url, method="HEAD",
                                 headers={"User-Agent": "fuxi-intel-bottles/1.0"})
    try:
        with urllib.request.urlopen(req, timeout=timeout) as r:
            return 200 <= r.status < 400
    except urllib.error.HTTPError as e:
        # Some CDNs reject HEAD; treat non-404 as "possibly present" so a GET
        # (with sha256 verification) can still decide.
        return e.code not in (404, 410)
    except Exception:
        return False


def intelbrew_bottle(name):
    """Resolve (url, sha256, tag, version) from an Intelbrew-core formula.

    The formula's root_url already encodes the release download prefix and
    `rebuild` encodes the `.bottle.N` suffix. Deriving the asset URL avoids the
    unauthenticated api.github.com release lookup (60 req/h per shared runner
    IP, frequently 403 rate limit exceeded).
    """
    text = fetch(INTELBREW_RAW + "/" + formula_path(name), auth=False).decode("utf-8", "replace")
    root = re.search(r'root_url "([^"]+)"', text)
    sha = re.search(r'sha256 cellar: ([^,]+), sonoma: "([0-9a-f]{64})"', text)
    if not root or not sha:
        raise RuntimeError("no Intelbrew sonoma bottle in formula: " + name)
    tag = root.group(1).rsplit("/", 1)[-1]
    assert tag.startswith(name + "-"), (tag, name)
    version = tag[len(name) + 1:]
    rb = re.search(r'^\s*rebuild\s+(\d+)\s*$', text, re.M)
    n = int(rb.group(1)) if rb else 0
    base = root.group(1).rstrip("/") + "/" + name + "-" + version + ".sonoma.bottle"
    candidates = []
    if n:
        candidates.append("%s.%d.tar.gz" % (base, n))
    candidates.append(base + ".tar.gz")
    candidates.extend("%s.%d.tar.gz" % (base, i) for i in range(4) if i != n)
    for url in candidates:
        if probe(url):
            return url, sha.group(2), "sonoma", version

    # Fallback: authenticated release API (GITHUB_TOKEN if provided by workflow).
    hdrs = {"User-Agent": "fuxi-intel-bottles/1.0"}
    if os.environ.get("GITHUB_TOKEN"):
        hdrs["Authorization"] = "Bearer " + os.environ["GITHUB_TOKEN"]
    print("  derived bottle URLs missed, falling back to release API: " + tag,
          flush=True)
    req = urllib.request.Request(INTELBREW_RELEASE + "/" + tag, headers=hdrs)
    with urllib.request.urlopen(req, timeout=60) as r:
        rel = json.loads(r.read())
    assets = [a["browser_download_url"] for a in rel.get("assets", [])
              if ".sonoma.bottle" in a["name"] and a["name"].endswith(".tar.gz")]
    if not assets:
        raise RuntimeError("no bottle asset in Intelbrew release tag: " + tag)
    return assets[0], sha.group(2), "sonoma", version


def fetch(url, dest=None, tries=4, timeout=300, auth=True):
    last = None
    for attempt in range(tries):
        try:
            hdrs = {"User-Agent": "fuxi-intel-bottles/1.0"}
            if auth:
                hdrs["Authorization"] = GHCR_ANON_BEARER
            req = urllib.request.Request(url, headers=hdrs)

            with urllib.request.urlopen(req, timeout=timeout) as r:
                if dest is None:
                    return r.read()
                tmp = dest + ".part"
                h = hashlib.sha256()
                total = 0
                with open(tmp, "wb") as f:
                    while True:
                        chunk = r.read(1024 * 1024)
                        if not chunk:
                            break
                        f.write(chunk)
                        h.update(chunk)
                        total += len(chunk)
                os.replace(tmp, dest)
                return total, h.hexdigest()
        except Exception as e:
            last = e
            print("  retry %d/%d %s: %s" % (attempt + 1, tries, url[:90], e),
                  flush=True)
            time.sleep(2 + 2 * attempt)
    raise RuntimeError("download failed: %s (%s)" % (url, last))


def check_clangpdb():
    """Mirror unixnu.util.clang_bin/validate_clang_bin so mismatch fails in tools."""
    import shutil
    llvm_lib = shutil.which('llvm-lib')
    lld_link = shutil.which('lld-link')
    if not llvm_lib or not lld_link:
        raise RuntimeError('CLANGPDB tools missing on PATH: llvm-lib=%s lld-link=%s'
                           % (llvm_lib, lld_link))
    clang = os.path.join(os.path.dirname(os.path.realpath(llvm_lib)), 'clang')
    versions = []
    for binary in (clang, lld_link):
        out = subprocess.check_output([binary, '--version'], text=True)
        m = re.search(r'\b(\d+\.\d+\.\d+)\b', out)
        versions.append(m.group(1) if m else '')
    print('CLANGPDB version check: clang %s, lld-link %s' % tuple(versions), flush=True)
    if not versions[0] or versions[0] != versions[1]:
        raise RuntimeError('CLANGPDB requires matching LLVM and LLD releases '
                           '(clang %s, LLD %s)' % tuple(versions))


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--index", default=DEFAULT_INDEX)
    ap.add_argument("--out", required=True)
    ap.add_argument("--only", default=",".join(WORKFLOW_CORE))
    ap.add_argument("--intelbrew", default=INTELBREW_DEFAULT)
    ap.add_argument("--install", action="store_true")
    ap.add_argument("--dry-run", action="store_true")
    args = ap.parse_args()

    print("fetching index:", args.index, flush=True)
    index = json.loads(fetch(args.index).decode("utf-8"))
    root = index["root_url"].rstrip("/")
    bottles = index["bottles"]
    print("index generated=%s tag=%s bottles=%d root=%s" % (
        index.get("generated_at"), index.get("tag"), len(bottles), root),
        flush=True)

    wanted = [x.strip() for x in args.only.split(",") if x.strip()]
    missing = [n for n in wanted if n not in bottles]
    if missing:
        print("ERROR: no Intel Sequoia bottle in index for: %s" % ", ".join(missing),
              file=sys.stderr, flush=True)
        return 2

    # Stable topological order, then any remaining wanted names alphabetically.
    ordered = [n for n in TOPO if n in wanted] + sorted(set(wanted) - set(TOPO))
    os.makedirs(args.out, exist_ok=True)
    paths = []
    for name in ordered:
        e = bottles[name]
        sha = e["sha256"]
        ver = e["version"]
        url = "%s/%s/blobs/sha256:%s" % (root, e["image"], sha)
        path = os.path.join(args.out, "%s--%s.%s.bottle.tar.gz" % (
            name, ver, index.get("tag", "sequoia")))
        print("BOTTLE %-14s %-10s %s" % (name, ver, sha[:12]), flush=True)
        if args.dry_run:
            print("  URL:", url, flush=True)
            paths.append(path)
            continue
        if os.path.exists(path):
            h = hashlib.sha256()
            with open(path, "rb") as f:
                for chunk in iter(lambda: f.read(1024 * 1024), b""):
                    h.update(chunk)
            if h.hexdigest() == sha:
                print("  cached OK", flush=True)
                paths.append(path)
                continue
        size, got = fetch(url, path)
        if got != sha:
            os.remove(path)
            print("ERROR: sha256 mismatch for %s: got %s want %s" % (
                name, got, sha), file=sys.stderr, flush=True)
            return 3
        print("  downloaded %d bytes, sha256 OK" % size, flush=True)
        paths.append(path)

    ib_wanted = [x.strip() for x in args.intelbrew.split(",") if x.strip()]
    ib_ordered = [n for n in INTELBREW_TOPO if n in ib_wanted] + \
        sorted(set(ib_wanted) - set(INTELBREW_TOPO))
    for name in ib_ordered:
        url, sha, tag, ver = intelbrew_bottle(name)
        path = os.path.join(args.out, "%s--%s.%s.bottle.tar.gz" % (name, ver, tag))
        print("INTELBREW %-12s %-12s %s" % (name, ver, sha[:12]), flush=True)
        if args.dry_run:
            print("  URL:", url, flush=True)
            paths.append(path)
            continue
        if os.path.exists(path):
            h = hashlib.sha256()
            with open(path, "rb") as f:
                for chunk in iter(lambda: f.read(1024 * 1024), b""):
                    h.update(chunk)
            if h.hexdigest() == sha:
                print("  cached OK", flush=True)
                paths.append(path)
                continue
        size, got = fetch(url, path, auth=False)
        if got != sha:
            os.remove(path)
            print("ERROR: sha256 mismatch for %s: got %s want %s" % (
                name, got, sha), file=sys.stderr, flush=True)
            return 3
        print("  downloaded %d bytes, sha256 OK" % size, flush=True)
        paths.append(path)

    if args.install and not args.dry_run:
        for path in paths:
            print("Installing local bottle:", os.path.basename(path), flush=True)
            # --ignore-dependencies prevents brew from resolving runtime/build
            # dependencies against homebrew-core API and silently falling back
            # to compiling cmake/lz4/xz/z3 from source on this Tier-3 platform.
            subprocess.check_call(["brew", "install", "--ignore-dependencies", path])
        # Fail fast here instead of 20 minutes later in "fetch and trust bundle":
        # _ssl must load libssl.4.dylib from openssl@4 before urllib can do HTTPS.
        subprocess.check_call([
            sys.executable, "-c",
            "import ssl, urllib.request; "
            "print('python ssl:', ssl.OPENSSL_VERSION, flush=True); "
            "urllib.request.urlopen('https://rdawebb.github.io/brewery-bottles/index.json', timeout=30).read(16); "
            "print('python https: OK', flush=True)"
        ])
        check_clangpdb()
    print("DONE: %d prebuilt Intel bottles ready" % len(paths), flush=True)
    return 0


if __name__ == "__main__":
    sys.exit(main())
