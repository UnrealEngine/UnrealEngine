# Copyright Epic Games, Inc. All Rights Reserved.
# Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

"""Helpers for the coverage records tests.

  records.py corpus DIR [CONTENT ...]
    Makes DIR empty, then writes each CONTENT to a file of its own in it.

  records.py records CONTROL_FILE OUT [--value-profile 0|1] [--line TEXT ...]
                     [--log LOG] [--add-feature CONTENT FEATURE ...]
                     [--no-final-line-feed]
    Writes the records file that -coverage_records reads, with a record for
    each input that a merge's CONTROL_FILE gives an FT line. --value-profile
    sets the header's value_profile, which is 1 unless given. Each --line adds
    TEXT as a line of its own, where \\t stands for a tab and {sha1:X} for the
    SHA-1 of the content X. Each --add-feature adds FEATURE to the features of
    the record of the content CONTENT. In TEXT and FEATURE, {stack:K} stands
    for the number of the Kth stack depth feature of a run that uses value
    profile as the header says, which needs --log to name a libFuzzer log of
    the same binary, from which the number of counters is read.
    --no-final-line-feed leaves out the last line's line feed, as in a file
    cut short.

  records.py same-inited LOG_A LOG_B
    Prints "INITED MATCHES" when the cov and ft of the INITED lines of the two
    libFuzzer logs are the same, and both lines otherwise.

  records.py ft-delta LOG_A LOG_B
    Prints "FT DELTA N", where N is the ft of LOG_B's INITED line less that of
    LOG_A's.
"""

import argparse
import hashlib
import os
import re
import shutil
import sys


def corpus(args):
  shutil.rmtree(args.dir, ignore_errors=True)
  os.makedirs(args.dir)
  for i, content in enumerate(args.contents):
    with open(os.path.join(args.dir, str(i)), 'wb') as f:
      f.write(content.encode('utf-8'))


def sha1(data):
  return hashlib.sha1(data).hexdigest()


def stack_features_begin(log, value_profile):
  """Returns the number of the first stack depth feature, which follows the
  counter features and, when value profile is on, its 65536 features."""
  with open(log, encoding='utf-8', errors='replace') as f:
    match = re.search(r'INFO: Loaded 1 modules +\((\d+) inline 8-bit counters\)',
                      f.read())
  if not match:
    sys.exit('%s has no line saying how many counters were loaded' % log)
  return 8 * int(match.group(1)) + (65536 if value_profile == '1' else 0)


def records(args):
  def expand(text):
    text = re.sub(r'\{sha1:([^}]*)\}', lambda m: sha1(m.group(1).encode()),
                  text)

    def stack(match):
      if not args.log:
        sys.exit('{stack:K} needs --log')
      return str(
          stack_features_begin(args.log, args.value_profile) +
          int(match.group(1)))

    return re.sub(r'\{stack:(\d+)\}', stack, text)

  with open(args.control_file, encoding='utf-8') as f:
    lines = f.read().splitlines()
  num_files = int(lines[0])
  paths = lines[2:2 + num_files]
  features, pcs = {}, {}
  for line in lines[2 + num_files:]:
    words = line.split(' ')
    if words[0] == 'FT':
      features[int(words[1])] = words[2:]
    elif words[0] == 'COV':
      pcs[int(words[1])] = words[2:]
  added = {}
  for content, feature in args.add_feature:
    added.setdefault(sha1(content.encode()), []).append(expand(feature))
  out = ['libfuzzer-coverage-records 1 value_profile=%s' % args.value_profile]
  for index in sorted(features):
    with open(paths[index], 'rb') as f:
      key = sha1(f.read())
    record_features = features[index] + added.pop(key, [])
    out.append('%s\t%s\t%s' % (key, ' '.join(record_features), ' '.join(
        pcs.get(index, []))))
  if added:
    sys.exit('--add-feature names a content that has no record')
  for text in args.line:
    out.append(expand(text).replace('\\t', '\t'))
  with open(args.out, 'w', encoding='utf-8', newline='') as f:
    f.write('\n'.join(out) + ('' if args.no_final_line_feed else '\n'))


def inited(log):
  """Returns the cov and ft of the INITED line of a libFuzzer log, or None."""
  with open(log, encoding='utf-8', errors='replace') as f:
    match = re.search(r'INITED cov: (\d+) ft: (\d+)', f.read())
  return tuple(map(int, match.groups())) if match else None


def ft_delta(args):
  a, b = inited(args.log_a), inited(args.log_b)
  if a is None or b is None:
    print('FT DELTA UNKNOWN: %r %r' % (a, b))
  else:
    print('FT DELTA %d' % (b[1] - a[1]))


def same_inited(args):
  found = [inited(args.log_a), inited(args.log_b)]
  if found[0] is not None and found[0] == found[1]:
    print('INITED MATCHES')
  else:
    print('INITED DIFFERS: %r %r' % tuple(found))


def main():
  parser = argparse.ArgumentParser()
  commands = parser.add_subparsers(dest='command', required=True)
  p = commands.add_parser('corpus')
  p.add_argument('dir')
  p.add_argument('contents', nargs='*')
  p.set_defaults(func=corpus)
  p = commands.add_parser('records')
  p.add_argument('control_file')
  p.add_argument('out')
  p.add_argument('--value-profile', default='1')
  p.add_argument('--line', action='append', default=[])
  p.add_argument('--log')
  p.add_argument('--add-feature', nargs=2, action='append', default=[])
  p.add_argument('--no-final-line-feed', action='store_true')
  p.set_defaults(func=records)
  p = commands.add_parser('same-inited')
  p.add_argument('log_a')
  p.add_argument('log_b')
  p.set_defaults(func=same_inited)
  p = commands.add_parser('ft-delta')
  p.add_argument('log_a')
  p.add_argument('log_b')
  p.set_defaults(func=ft_delta)
  args = parser.parse_args()
  args.func(args)


if __name__ == '__main__':
  sys.exit(main())
