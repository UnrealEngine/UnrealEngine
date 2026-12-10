// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

// RUN: clang++ -fautortfm -fno-exceptions %linux_x64_options -fsyntax-only -Xclang -ast-dump %s 2>&1 | FileCheck %s %filecheck_options

// Tests that the [[clang::autortfm_inlined_query]] attribute parses and
// attaches to function declarations, and that the engine runtime header's
// C++ wrappers carry the attribute via UE_AUTORTFM_INLINED_QUERY. Behaviour
// of the annotation is exercised by the open-only-block / mode-inference
// lit tests once those phases land.

#include "AutoRTFM.h"

// Verify a user-defined annotation parses and attaches.
[[clang::autortfm_inlined_query]] bool MyClosedQuery()
{
    return autortfm_is_closed();
}

// Engine runtime wrappers appear in AutoRTFM.h source order. FileCheck scans
// forward; each FunctionDecl is followed by its AutoRTFMInlinedQueryAttr.
namespace AutoRTFMTest
{
    inline void EnsureReferenced()
    {
        (void)&AutoRTFM::IsClosed;
        (void)&AutoRTFM::ContextStatus;
        (void)&AutoRTFM::IsTransactional;
        (void)&AutoRTFM::IsIdle;
        (void)&AutoRTFM::IsCommitting;
        (void)&AutoRTFM::IsAborting;
        (void)&AutoRTFM::IsRetrying;
        (void)&AutoRTFM::UnreachableIfTransactional;
        (void)&AutoRTFM::UnreachableIfClosed;
    }
}

// CHECK: FunctionDecl {{.*}} used IsClosed{{ }}
// CHECK: AutoRTFMInlinedQueryAttr
// CHECK: FunctionDecl {{.*}} used ContextStatus{{ }}
// CHECK: AutoRTFMInlinedQueryAttr
// CHECK: FunctionDecl {{.*}} used IsTransactional{{ }}
// CHECK: AutoRTFMInlinedQueryAttr
// CHECK: FunctionDecl {{.*}} used IsIdle{{ }}
// CHECK: AutoRTFMInlinedQueryAttr
// CHECK: FunctionDecl {{.*}} used IsCommitting{{ }}
// CHECK: AutoRTFMInlinedQueryAttr
// CHECK: FunctionDecl {{.*}} used IsAborting{{ }}
// CHECK: AutoRTFMInlinedQueryAttr
// CHECK: FunctionDecl {{.*}} used IsRetrying{{ }}
// CHECK: AutoRTFMInlinedQueryAttr

// IsCommittingOrAborting has a complex body (switch on ContextStatus()), so it
// is intentionally NOT annotated. The next inlined-query wrapper after it is
// UnreachableIfTransactional.
// CHECK: FunctionDecl {{.*}} used UnreachableIfTransactional{{ }}
// CHECK: AutoRTFMInlinedQueryAttr
// CHECK: FunctionDecl {{.*}} used UnreachableIfClosed{{ }}
// CHECK: AutoRTFMInlinedQueryAttr

// The user-defined MyClosedQuery appears later in the dump.
// CHECK: FunctionDecl {{.*}} MyClosedQuery
// CHECK: AutoRTFMInlinedQueryAttr
