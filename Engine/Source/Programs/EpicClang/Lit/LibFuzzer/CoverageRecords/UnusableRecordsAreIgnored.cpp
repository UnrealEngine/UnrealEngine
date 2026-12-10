// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

// RUN: clang-cl %windows_fuzzer_options /c /Fo%t.obj %S/Inputs/Target.cpp
// RUN: lld-link %windows_fuzzer_link_options /out:%t.exe %t.obj
// RUN: %python %S/Inputs/records.py corpus %t.recorded A BB
// RUN: %python %S/Inputs/records.py corpus %t.merged
// RUN: rm -f %t.cf
// RUN: %t.exe -merge=1 -use_value_profile=0 -merge_control_file=%t.cf %t.merged %t.recorded
// RUN: %python %S/Inputs/records.py corpus %t.all A BB C

// RUN: %python %S/Inputs/records.py records %t.cf %t.novp --value-profile 0
// RUN: %t.exe -runs=0 -use_value_profile=1 -coverage_records=%t.novp %t.all 2>&1 | FileCheck %s %filecheck_options --check-prefixes=ALL,NOVP

// RUN: %python %S/Inputs/records.py records %t.cf %t.pc --line "{sha1:Z}\t\t4294967295"
// RUN: %t.exe -runs=0 -coverage_records=%t.pc %t.all 2>&1 | FileCheck %s %filecheck_options --check-prefixes=ALL,PC

// RUN: %python %S/Inputs/records.py records %t.cf %t.feature --line "{sha1:Z}\t4294967295\t"
// RUN: %t.exe -runs=0 -coverage_records=%t.feature %t.all 2>&1 | FileCheck %s %filecheck_options --check-prefixes=ALL,FEATURE

// RUN: %python %S/Inputs/records.py records %t.cf %t.malformed --line "{sha1:Z}\tnot numbers\t"
// RUN: %t.exe -runs=0 -coverage_records=%t.malformed %t.all 2>&1 | FileCheck %s %filecheck_options --check-prefixes=ALL,MALFORMED

// RUN: %python %S/Inputs/records.py records %t.cf %t.duplicate --line "{sha1:Z}\t\t" --line "{sha1:Z}\t\t"
// RUN: %t.exe -runs=0 -coverage_records=%t.duplicate %t.all 2>&1 | FileCheck %s %filecheck_options --check-prefixes=ALL,DUPLICATE

// RUN: %python %S/Inputs/records.py records %t.cf %t.cut --no-final-line-feed
// RUN: %t.exe -runs=0 -coverage_records=%t.cut %t.all 2>&1 | FileCheck %s %filecheck_options --check-prefixes=ALL,CUT

// RUN: %t.exe -runs=0 -coverage_records=%t.cf %t.all 2>&1 | FileCheck %s %filecheck_options --check-prefixes=ALL,HEADER

// RUN: %t.exe -runs=0 -coverage_records=%t.missing %t.all 2>&1 | FileCheck %s %filecheck_options --check-prefixes=ALL,MISSING

// Checks that a records file that can't be used is ignored as a whole, with a
// warning that says why, and that every seed input then runs. Records can't be
// used when they were made without value profile and the run uses it, when one
// of them names a PC or a feature that the binary doesn't have, when a line or
// the header can't be read, when two records have the same key, when the last
// line has no line feed, as in a file cut short, and when the file doesn't
// exist.

// NOVP: WARNING: -coverage_records: ignoring '{{.*}}': it was recorded without value profile, which this run uses
// PC: WARNING: -coverage_records: ignoring '{{.*}}': line {{[0-9]+}}: a record has a PC that this binary doesn't have
// FEATURE: WARNING: -coverage_records: ignoring '{{.*}}': line {{[0-9]+}}: a record has a feature that this binary doesn't have
// MALFORMED: WARNING: -coverage_records: ignoring '{{.*}}': line {{[0-9]+}}: a record's features or PCs aren't numbers
// DUPLICATE: WARNING: -coverage_records: ignoring '{{.*}}': line {{[0-9]+}}: two records have the same key
// CUT: WARNING: -coverage_records: ignoring '{{.*}}': line {{[0-9]+}}: the last record has no line feed, so the file may be cut short
// HEADER: WARNING: -coverage_records: ignoring '{{.*}}': it isn't a coverage records file
// MISSING: WARNING: -coverage_records: ignoring '{{.*}}': it can't be read
// ALL-NOT: -coverage_records: loaded
// ALL-DAG: RAN A
// ALL-DAG: RAN BB
// ALL-DAG: RAN C
// ALL: INITED
