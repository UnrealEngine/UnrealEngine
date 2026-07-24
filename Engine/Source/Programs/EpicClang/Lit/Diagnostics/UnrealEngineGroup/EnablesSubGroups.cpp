// Copyright Epic Games, Inc. All Rights Reserved.

// The -Wunreal-engine umbrella group turns on every Unreal Engine convention
// diagnostic. Instead of relying on a warning firing, this asks diagtool to dump
// the diagnostics enabled for the -Wunreal-engine command line and confirms that
// diagnostics from each sub-group are enabled. diagtool prints each enabled
// diagnostic followed by its own sub-group in brackets, so the presence of both
// sub-group flags proves the umbrella enabled both.

// RUN: diagtool show-enabled -Wunreal-engine %s | FileCheck %s

// CHECK-DAG: [-Wunreal-engine-symbol-export]
// CHECK-DAG: [-Wunreal-engine-minimal-api]
