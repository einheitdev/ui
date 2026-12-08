"""Tests of tools/build_xterm.py: what a tarball must be to be used,
which files are taken out of it, and what --check compares."""

import io
import pathlib
import sys
import tarfile
import tempfile
import unittest

sys.path.insert(0, str(pathlib.Path(__file__).resolve().parent))

import build_xterm  # noqa: E402  pylint: disable=wrong-import-position

def tarball(files):
  """A gzipped tar of {name: bytes}, as npm packs one."""
  buf = io.BytesIO()
  with tarfile.open(fileobj=buf, mode='w:gz') as tar:
    for name, data in files.items():
      info = tarfile.TarInfo(name)
      info.size = len(data)
      tar.addfile(info, io.BytesIO(data))
  return buf.getvalue()

def package(data, files):
  """A lock entry pinning `data`."""
  return {'name': 'x', 'version': '1.0.0', 'tarball': 'https://x/x.tgz',
          'integrity': build_xterm.integrity(data), 'files': files}

class BuildXterm(unittest.TestCase):
  """A tarball is used only as pinned, and only for what it names."""

  def test_the_named_files_are_taken_out(self):
    data = tarball({'package/lib/x.js': b'js', 'package/evil.sh': b'rm',
                    'package/LICENSE': b'MIT'})
    got = build_xterm.extract(
        package(data, {'package/lib/x.js': 'xterm/x.js',
                       'package/LICENSE': 'xterm/LICENSE'}), data)
    self.assertEqual(got, {'xterm/x.js': b'js', 'xterm/LICENSE': b'MIT'})

  def test_a_tarball_that_is_not_the_pinned_one_is_refused(self):
    pinned = tarball({'package/lib/x.js': b'js'})
    other = tarball({'package/lib/x.js': b'js, changed'})
    with self.assertRaisesRegex(ValueError, 'not the pinned'):
      build_xterm.extract(package(pinned, {'package/lib/x.js': 'x.js'}),
                          other)

  def test_a_file_the_lock_names_must_be_there(self):
    data = tarball({'package/lib/x.js': b'js'})
    with self.assertRaisesRegex(ValueError, 'has no package/css/x.css'):
      build_xterm.extract(package(data, {'package/css/x.css': 'x.css'}),
                          data)

  def test_build_fetches_each_tarball_once(self):
    data = tarball({'package/lib/x.js': b'js'})
    asked = []

    def get(url):
      asked.append(url)
      return data
    lock = {'packages': [package(data, {'package/lib/x.js': 'xterm/x.js'})]}
    self.assertEqual(build_xterm.build(lock, get), {'xterm/x.js': b'js'})
    self.assertEqual(asked, ['https://x/x.tgz'])

  def test_check_says_what_differs_from_what_is_committed(self):
    files = {'xterm/x.js': b'js'}
    with tempfile.TemporaryDirectory() as d:
      assets = pathlib.Path(d) / 'assets'
      digests = pathlib.Path(d) / 'FILES.sha256'
      self.assertEqual(len(build_xterm.check(files, assets, digests)), 2)
      (assets / 'xterm').mkdir(parents=True)
      (assets / 'xterm' / 'x.js').write_bytes(b'js')
      digests.write_text(build_xterm.digest_lines(files))
      self.assertEqual(build_xterm.check(files, assets, digests), [])
      (assets / 'xterm' / 'x.js').write_bytes(b'changed')
      self.assertEqual(build_xterm.check(files, assets, digests),
                       ['xterm/x.js is not what the pinned tarball holds'])

  def test_the_committed_lock_names_the_two_packages(self):
    lock = build_xterm.json.loads(build_xterm.LOCK.read_text())
    names = [p['name'] for p in lock['packages']]
    self.assertEqual(names, ['@xterm/xterm', '@xterm/addon-fit'])
    for p in lock['packages']:
      self.assertTrue(p['integrity'].startswith('sha512-'))
      self.assertEqual(p['license'], 'MIT')

if __name__ == '__main__':
  unittest.main()
