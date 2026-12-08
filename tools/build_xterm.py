#!/usr/bin/env python3
"""Fetch assets/xterm/, the console's terminal emulator, from npm.

xterm.js ships built: its npm tarball holds lib/xterm.js (one file, no
imports) and css/xterm.css, and the fit addon its lib/addon-fit.js. So
nothing is built here; what is reproducible is which bytes they are.

  tools/build_xterm.py            fetch, verify, write the files and
                                  their digests
  tools/build_xterm.py --check    fetch, verify, and compare with what
                                  is committed

What goes in is pinned in tools/xterm/xterm.lock.json: each package's
version, its tarball's URL and npm's integrity (SHA-512 of the
tarball). A tarball whose hash is not that is refused before anything
is read from it, and only the files the lock names are taken out of
it. tools/xterm/FILES.sha256 records the files written; `--check` is
how to see that it still holds.

To upgrade: put the new version, its tarball and its dist.integrity
(`npm view @xterm/xterm@<v> dist`) in the lock, run this script, look
at the diff, and commit the lock, the digests and the assets together.
"""

import argparse
import base64
import hashlib
import io
import json
import pathlib
import sys
import tarfile
import urllib.request

TOOLS = pathlib.Path(__file__).resolve().parent
LOCK = TOOLS / 'xterm' / 'xterm.lock.json'
DIGESTS = TOOLS / 'xterm' / 'FILES.sha256'
ASSETS = TOOLS.parent / 'assets'
# The most a tarball may be: xterm's is about 1 MiB.
MOST_BYTES = 16 * 1024 * 1024

def fetch(url):
  """The bytes at `url`, at most MOST_BYTES of them."""
  with urllib.request.urlopen(url, timeout=60) as r:
    data = r.read(MOST_BYTES + 1)
  if len(data) > MOST_BYTES:
    raise ValueError(f'{url} is larger than {MOST_BYTES} bytes')
  return data

def integrity(data):
  """npm's integrity string of `data`: sha512-<base64>."""
  return 'sha512-' + base64.b64encode(hashlib.sha512(data).digest()).decode()

def extract(package, data):
  """The files `package` names, from its tarball `data`.

  Args:
    package: One entry of the lock.
    data: The tarball's bytes.

  Returns:
    {asset path: bytes}.

  Raises:
    ValueError: The tarball is not the one pinned, or lacks a file.
  """
  got = integrity(data)
  if got != package['integrity']:
    raise ValueError(f"{package['name']}@{package['version']}: the "
                     f"tarball's integrity is {got}, not the pinned "
                     f"{package['integrity']}")
  out = {}
  with tarfile.open(fileobj=io.BytesIO(data), mode='r:gz') as tar:
    for member, dest in package['files'].items():
      try:
        info = tar.getmember(member)
      except KeyError as e:
        raise ValueError(f"{package['name']} has no {member}") from e
      if not info.isfile():
        raise ValueError(f"{package['name']}: {member} is not a file")
      out[dest] = tar.extractfile(info).read()
  return out

def digest_lines(files):
  """FILES.sha256's text for `files` ({path: bytes}), sorted."""
  return ''.join(f'{hashlib.sha256(files[p]).hexdigest()}  {p}\n'
                 for p in sorted(files))

def build(lock, get=fetch):
  """Every file of every package in `lock`.

  Args:
    lock: The parsed lock.
    get: How a URL is fetched; a test hands in its own.

  Returns:
    {asset path: bytes}.
  """
  files = {}
  for package in lock['packages']:
    files.update(extract(package, get(package['tarball'])))
  return files

def check(files, assets=ASSETS, digests=DIGESTS):
  """What differs between `files` and what is committed: sentences."""
  wrong = []
  for path, data in sorted(files.items()):
    have = assets / path
    if not have.exists():
      wrong.append(f'{path} is not committed')
    elif have.read_bytes() != data:
      wrong.append(f'{path} is not what the pinned tarball holds')
  if not digests.exists() or digests.read_text() != digest_lines(files):
    wrong.append(f'{digests.name} does not record these files')
  return wrong

def main(argv=None):
  """Fetch and write, or fetch and compare."""
  ap = argparse.ArgumentParser(description=__doc__.split('\n', 1)[0])
  ap.add_argument('--check', action='store_true',
                  help='compare with what is committed, write nothing')
  args = ap.parse_args(argv)
  lock = json.loads(LOCK.read_text())
  files = build(lock)
  if args.check:
    wrong = check(files)
    for w in wrong:
      print(w, file=sys.stderr)
    return 1 if wrong else 0
  for path, data in files.items():
    (ASSETS / path).parent.mkdir(parents=True, exist_ok=True)
    (ASSETS / path).write_bytes(data)
  DIGESTS.write_text(digest_lines(files))
  for path in sorted(files):
    print(f'{path}: {len(files[path])} bytes')
  return 0

if __name__ == '__main__':
  sys.exit(main())
