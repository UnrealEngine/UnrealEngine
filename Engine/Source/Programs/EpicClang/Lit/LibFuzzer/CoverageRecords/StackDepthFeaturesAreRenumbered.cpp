// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

// RUN: clang-cl %windows_fuzzer_options /c /Fo%t.obj %S/Inputs/Target.cpp
// RUN: lld-link %windows_fuzzer_link_options /out:%t.exe %t.obj
// RUN: %python %S/Inputs/records.py corpus %t.recorded A BB CMP!
// RUN: %python %S/Inputs/records.py corpus %t.merged
// RUN: rm -f %t.cf
// RUN: %t.exe -merge=1 -use_value_profile=1 -merge_control_file=%t.cf %t.merged %t.recorded > %t.merge.log 2>&1
// RUN: %python %S/Inputs/records.py corpus %t.all A BB CMP! B C
// RUN: %python %S/Inputs/records.py records %t.cf %t.records
// RUN: %python %S/Inputs/records.py records %t.cf %t.first --log %t.merge.log --add-feature A "{stack:0}"
// RUN: %python %S/Inputs/records.py records %t.cf %t.last --log %t.merge.log --add-feature A "{stack:495}"
// RUN: %python %S/Inputs/records.py records %t.cf %t.past --log %t.merge.log --add-feature A "{stack:496}"

// RUN: %t.exe -runs=0 -use_value_profile=1 -coverage_records=%t.records %t.all > %t.vp.log 2>&1
// RUN: %t.exe -runs=0 -use_value_profile=1 -coverage_records=%t.first %t.all > %t.vp.first.log 2>&1
// RUN: FileCheck %s %filecheck_options --input-file=%t.vp.first.log --check-prefix=USED --implicit-check-not="-coverage_records: ignoring"
// RUN: %python %S/Inputs/records.py ft-delta %t.vp.log %t.vp.first.log | FileCheck %s %filecheck_options --check-prefix=ONE
// RUN: %t.exe -runs=0 -use_value_profile=1 -coverage_records=%t.last %t.all > %t.vp.last.log 2>&1
// RUN: FileCheck %s %filecheck_options --input-file=%t.vp.last.log --check-prefix=USED --implicit-check-not="-coverage_records: ignoring"
// RUN: %python %S/Inputs/records.py ft-delta %t.vp.log %t.vp.last.log | FileCheck %s %filecheck_options --check-prefix=ONE

// RUN: %t.exe -runs=0 -use_value_profile=0 -coverage_records=%t.records %t.all > %t.novp.log 2>&1
// RUN: %t.exe -runs=0 -use_value_profile=0 -coverage_records=%t.first %t.all > %t.novp.first.log 2>&1
// RUN: FileCheck %s %filecheck_options --input-file=%t.novp.first.log --check-prefix=USED --implicit-check-not="-coverage_records: ignoring"
// RUN: %python %S/Inputs/records.py ft-delta %t.novp.log %t.novp.first.log | FileCheck %s %filecheck_options --check-prefix=ONE
// RUN: %t.exe -runs=0 -use_value_profile=0 -coverage_records=%t.last %t.all > %t.novp.last.log 2>&1
// RUN: FileCheck %s %filecheck_options --input-file=%t.novp.last.log --check-prefix=USED --implicit-check-not="-coverage_records: ignoring"
// RUN: %python %S/Inputs/records.py ft-delta %t.novp.log %t.novp.last.log | FileCheck %s %filecheck_options --check-prefix=ONE

// RUN: %t.exe -runs=0 -use_value_profile=1 -coverage_records=%t.past %t.all 2>&1 | FileCheck %s %filecheck_options --check-prefix=PAST
// RUN: %t.exe -runs=0 -use_value_profile=0 -coverage_records=%t.past %t.all 2>&1 | FileCheck %s %filecheck_options --check-prefix=PAST

// Checks that a record's stack depth features are used, with and without value
// profile, from records made with it. libFuzzer numbers the stack depth
// features after the value profile features, and only when value profile is
// on, so a run without value profile moves them to where it numbers them.
// The first and the last stack depth feature each add one feature to the
// corpus, and a feature past the last makes the file unusable.
//
// The driver gives only Linux targets stack depth instrumentation, and the
// Windows runtime doesn't track it, so the stack depth features here are
// written into the records by hand. This test can't tell where a run without
// value profile numbers them, only that it keeps them.

// USED: INFO: -coverage_records: took the coverage of 3 of 5 seed inputs from records

// ONE: FT DELTA 1

// PAST: WARNING: -coverage_records: ignoring '{{.*}}': line {{[0-9]+}}: a record has a feature that this binary doesn't have
