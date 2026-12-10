// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

// RUN: clang-cl %windows_fuzzer_options /c /Fo%t.obj %S/Inputs/Target.cpp
// RUN: lld-link %windows_fuzzer_link_options /out:%t.exe %t.obj
// RUN: %python %S/Inputs/records.py corpus %t.recorded A BB CMP!
// RUN: %python %S/Inputs/records.py corpus %t.merged
// RUN: rm -f %t.cf
// RUN: %t.exe -merge=1 -use_value_profile=1 -merge_control_file=%t.cf %t.merged %t.recorded
// RUN: %python %S/Inputs/records.py records %t.cf %t.records
// RUN: %python %S/Inputs/records.py corpus %t.all A BB CMP! B
// RUN: rm -f %t.ran
// RUN: env MERGE_RAN_LOG=%t.ran %t.exe -fork=1 -max_total_time=1 -coverage_records=%t.records %t.all > %t.log 2>&1
// RUN: FileCheck %s %filecheck_options --input-file=%t.log
// RUN: FileCheck %s %filecheck_options --input-file=%t.ran --check-prefix=MERGE --implicit-check-not="RAN A" --implicit-check-not="RAN BB" --implicit-check-not="RAN CMP!"

// Checks that in fork mode, the seeds whose content has a record are kept
// from their record, because each adds features, and aren't run by the merge
// that loads the seed corpus, and that the seed without a record is merged as
// usual and kept for the branch only it covers.

// CHECK: INFO: -coverage_records: loaded 3 records
// CHECK: INFO: -coverage_records: took the coverage of 3 of 4 seed inputs from records
// CHECK: INFO: -fork=1: 4 seed inputs

// MERGE: RAN B
