#!/usr/bin/env python3
"""Tests of build_cm6.py that need neither npm nor a network."""

import hashlib
import json
import pathlib
import sys
import tempfile
import unittest

sys.path.insert(0, str(pathlib.Path(__file__).resolve().parent))

import build_cm6  # noqa: E402

class FakeRun:
  """Stands in for subprocess.run: records, and writes a bundle."""

  def __init__(self, payload=b'bundle'):
    self.calls = []
    self.payload = payload

  def __call__(self, argv, cwd, check):
    self.calls.append((list(argv), pathlib.Path(cwd), check))
    if 'esbuild' in argv:
      out = [a for a in argv if a.startswith('--outfile=')][0]
      (pathlib.Path(cwd) / out.split('=', 1)[1]).write_bytes(self.payload)

class BuildCm6Test(unittest.TestCase):

  def test_digest_line_is_what_sha256sum_writes(self):
    line = build_cm6.digest_line(b'abc')
    self.assertEqual(
        line, hashlib.sha256(b'abc').hexdigest() + '  codemirror.js\n')

  def test_install_is_exact_and_runs_no_package_script(self):
    argv = build_cm6.install_command()
    self.assertEqual(argv[:2], ['npm', 'ci'])
    self.assertIn('--ignore-scripts', argv)

  def test_esbuild_is_the_pinned_one_not_a_download(self):
    argv = build_cm6.bundle_command('out.js')
    self.assertEqual(argv[:3], ['npx', '--no-install', 'esbuild'])
    self.assertIn('--outfile=out.js', argv)
    self.assertIn('--format=iife', argv)

  def test_build_copies_the_inputs_and_runs_both_steps_in_scratch(self):
    run = FakeRun(b'built bytes')
    built = build_cm6.build(run=run)
    self.assertEqual(built, b'built bytes')
    self.assertEqual([c[0][0] for c in run.calls], ['npm', 'npx'])
    work = run.calls[0][1]
    self.assertNotEqual(work, build_cm6.SOURCES)
    self.assertTrue(all(c[2] for c in run.calls))
    # The scratch directory is gone when the build returns.
    self.assertFalse(work.exists())

  def test_check_names_a_bundle_that_is_not_what_was_built(self):
    with tempfile.TemporaryDirectory() as d:
      d = pathlib.Path(d)
      bundle, recorded = d / 'codemirror.js', d / 'BUNDLE.sha256'
      self.assertEqual(len(build_cm6.check(b'x', bundle, recorded)), 2)
      bundle.write_bytes(b'x')
      recorded.write_text(build_cm6.digest_line(b'x'))
      self.assertEqual(build_cm6.check(b'x', bundle, recorded), [])
      problems = build_cm6.check(b'y', bundle, recorded)
      self.assertEqual(len(problems), 2)
      self.assertIn('is not what the pinned sources build', problems[0])

  def test_the_committed_bundle_is_the_one_the_digest_records(self):
    self.assertEqual(build_cm6.DIGEST.read_text(),
                     build_cm6.digest_line(build_cm6.BUNDLE.read_bytes()))

  def test_every_dependency_is_an_exact_version_and_locked(self):
    package = json.loads((build_cm6.SOURCES / 'package.json').read_text())
    lock = json.loads((build_cm6.SOURCES / 'package-lock.json').read_text())
    for name, version in package['dependencies'].items():
      self.assertRegex(version, r'^\d+\.\d+\.\d+$', name)
      locked = lock['packages']['node_modules/' + name]
      self.assertEqual(locked['version'], version, name)
      self.assertTrue(locked['integrity'].startswith('sha512-'), name)
    for path, entry in lock['packages'].items():
      if path:
        self.assertIn('integrity', entry, path)

if __name__ == '__main__':
  unittest.main()
