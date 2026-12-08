#!/usr/bin/env python3
"""Rebuild assets/cm6/codemirror.js, the one-file bundle of CodeMirror 6.

CodeMirror 6 ships as ES modules with bare imports, which a browser
cannot load without a bundler, and the framework has no build step and
no node_modules. So the bundle is built here, once per upgrade, and the
result is committed.

  tools/build_cm6.py            build, and write the bundle and its digest
  tools/build_cm6.py --check    build, and compare with what is committed

What goes in is pinned: `tools/cm6/package.json` names exact versions
and `tools/cm6/package-lock.json` every transitive one with its
integrity hash. `npm ci` installs exactly that or fails, esbuild is one
of the pinned packages, and the build runs in a scratch directory, so
the same lock file gives the same bytes. `tools/cm6/BUNDLE.sha256`
records them; `--check` is how to see that it still holds.

To upgrade: edit the versions in package.json, run
`npm install --package-lock-only --ignore-scripts` in tools/cm6, then
this script, and commit all four files together.
"""

import argparse
import hashlib
import pathlib
import shutil
import subprocess
import sys
import tempfile

TOOLS = pathlib.Path(__file__).resolve().parent
SOURCES = TOOLS / 'cm6'
BUNDLE = TOOLS.parent / 'assets' / 'cm6' / 'codemirror.js'
DIGEST = SOURCES / 'BUNDLE.sha256'
INPUTS = ('package.json', 'package-lock.json', 'entry.js')

def digest(data):
  """The hex SHA-256 of `data`."""
  return hashlib.sha256(data).hexdigest()

def digest_line(data, name='codemirror.js'):
  """The line BUNDLE.sha256 holds for a bundle: `sha256sum`'s form."""
  return f'{digest(data)}  {name}\n'

def install_command():
  """The command that installs exactly what the lock file names."""
  return ['npm', 'ci', '--ignore-scripts', '--no-audit', '--no-fund']

def bundle_command(out):
  """The esbuild command that writes the bundle to `out`."""
  return ['npx', '--no-install', 'esbuild', 'entry.js', '--bundle',
          '--format=iife', '--minify', '--legal-comments=none',
          '--target=es2020', f'--outfile={out}']

def build(sources=SOURCES, run=subprocess.run):
  """Build the bundle from `sources` in a scratch directory.

  Args:
    sources: The directory holding package.json, its lock and entry.js.
    run: How a command is run; a test hands in its own.

  Returns:
    The bundle's bytes.
  """
  with tempfile.TemporaryDirectory(prefix='cm6-') as work:
    work = pathlib.Path(work)
    for name in INPUTS:
      shutil.copy(sources / name, work / name)
    run(install_command(), cwd=work, check=True)
    out = work / 'cm6.js'
    run(bundle_command(out.name), cwd=work, check=True)
    return out.read_bytes()

def check(built, bundle=BUNDLE, recorded=DIGEST):
  """What differs between a fresh build and what is committed.

  Returns:
    A list of sentences; empty when the bundle and its recorded digest
    are both what was just built.
  """
  problems = []
  if not bundle.exists():
    problems.append(f'{bundle} does not exist')
  elif bundle.read_bytes() != built:
    problems.append(
        f'{bundle} is not what the pinned sources build '
        f'(committed {digest(bundle.read_bytes())[:12]}, '
        f'built {digest(built)[:12]})')
  if not recorded.exists():
    problems.append(f'{recorded} does not exist')
  elif recorded.read_text() != digest_line(built):
    problems.append(f'{recorded} does not record the built bundle')
  return problems

def main(argv=None):
  """Build, then write or compare. Returns the exit code."""
  parser = argparse.ArgumentParser(description=__doc__.split('\n')[0])
  parser.add_argument('--check', action='store_true',
                      help='compare with the committed bundle, write nothing')
  args = parser.parse_args(argv)
  built = build()
  if args.check:
    problems = check(built)
    for line in problems:
      print(line, file=sys.stderr)
    if not problems:
      print(f'{BUNDLE} is what the pinned sources build '
            f'({len(built)} bytes, sha256 {digest(built)[:12]})')
    return 1 if problems else 0
  BUNDLE.parent.mkdir(parents=True, exist_ok=True)
  BUNDLE.write_bytes(built)
  DIGEST.write_text(digest_line(built))
  print(f'wrote {BUNDLE} ({len(built)} bytes, sha256 {digest(built)[:12]})')
  return 0

if __name__ == '__main__':
  sys.exit(main())
