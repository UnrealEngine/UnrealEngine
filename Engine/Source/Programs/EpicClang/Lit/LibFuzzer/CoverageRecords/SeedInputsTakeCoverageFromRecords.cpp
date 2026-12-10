// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

// RUN: clang-cl %windows_fuzzer_options /c /Fo%t.obj %S/Inputs/Target.cpp
// RUN: lld-link %windows_fuzzer_link_options /out:%t.exe %t.obj
// RUN: %python %S/Inputs/records.py corpus %t.recorded A BB CMP!
// RUN: %python %S/Inputs/records.py corpus %t.merged
// RUN: rm -f %t.cf
// RUN: %t.exe -merge=1 -use_value_profile=1 -merge_control_file=%t.cf %t.merged %t.recorded
// RUN: %python %S/Inputs/records.py records %t.cf %t.records
// RUN: %python %S/Inputs/records.py corpus %t.all A BB CMP! B C

// RUN: %t.exe -runs=0 -use_value_profile=1 %t.all > %t.vp.plain.log 2>&1
// RUN: %t.exe -runs=0 -use_value_profile=1 -coverage_records=%t.records %t.all > %t.vp.records.log 2>&1
// RUN: FileCheck %s %filecheck_options --input-file=%t.vp.records.log --implicit-check-not="RAN A" --implicit-check-not="RAN BB" --implicit-check-not="RAN CMP!"
// RUN: %python %S/Inputs/records.py same-inited %t.vp.plain.log %t.vp.records.log | FileCheck %s %filecheck_options --check-prefix=SAME

// RUN: %t.exe -runs=0 -use_value_profile=0 %t.all > %t.plain.log 2>&1
// RUN: %t.exe -runs=0 -use_value_profile=0 -coverage_records=%t.records %t.all > %t.records.log 2>&1
// RUN: FileCheck %s %filecheck_options --input-file=%t.records.log --implicit-check-not="RAN A" --implicit-check-not="RAN BB" --implicit-check-not="RAN CMP!"
// RUN: %python %S/Inputs/records.py same-inited %t.plain.log %t.records.log | FileCheck %s %filecheck_options --check-prefix=SAME

// RUN: %python %S/Inputs/records.py records %t.cf %t.empty --line "{sha1:C}\t\t"
// RUN: %t.exe -runs=0 -use_value_profile=1 -coverage_records=%t.empty %t.all 2>&1 | FileCheck %s %filecheck_options --check-prefix=EMPTY --implicit-check-not="RAN C"

// Checks that a seed corpus input whose content has a record isn't run, that
// every other input is, and that the corpus ends up with the coverage it gets
// when every input runs. That holds with and without value profile, from
// records made with it. A record with no features or PCs, which is the
// file's last, is taken too.

// CHECK: INFO: -coverage_records: loaded 3 records
// CHECK-DAG: RAN B
// CHECK-DAG: RAN C
// CHECK: INFO: -coverage_records: took the coverage of 3 of 5 seed inputs from records
// CHECK: INITED

// SAME: INITED MATCHES

// EMPTY: INFO: -coverage_records: loaded 4 records
// EMPTY: INFO: -coverage_records: took the coverage of 4 of 5 seed inputs from records
