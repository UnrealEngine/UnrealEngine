// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

// RUN: not clang++ -fautortfm -fno-exceptions %linux_x64_options -fsyntax-only %s 2>&1 | FileCheck %s %filecheck_options
// RUN: not clang++ -fautortfm -fno-exceptions %linux_aarch64_options -fsyntax-only %s 2>&1 | FileCheck %s %filecheck_options

// An unguarded disabled call carries a note for every guard-shaped condition on
// a path that reaches it but whose shape the recognizer could not classify. The
// condition here sits inside an open-only region, the else arm of an
// autortfm_is_closed() branch, while the call it reaches is also reachable
// without entering that region and so is still reported. The guard fixpoint has
// to visit the blocks of an open-only region to carry the bit out of it, which
// it once did not, and the note went missing.

#include "AutoRTFM.h"

extern "C" AUTORTFM_DISABLE void DisabledFunction();

extern bool Unrelated();

// CHECK: error: call to AutoRTFM-disabled function 'DisabledFunction'
// CHECK: :[[# @LINE + 8]]:{{[0-9]+}}: note: this condition was not recognized as an AutoRTFM closed-context guard
extern "C" void Enabled(bool Condition)
{
	if (Condition)
	{
		if (autortfm_is_closed())
		{
		}
		else if (autortfm_is_closed() & Unrelated())
		{
		}
	}
	DisabledFunction();
}
