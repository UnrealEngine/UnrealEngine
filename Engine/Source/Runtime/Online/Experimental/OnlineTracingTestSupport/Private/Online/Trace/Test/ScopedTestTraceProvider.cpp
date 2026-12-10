// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Online/Trace/Test/ScopedTestTraceProvider.h"

#include "Misc/AssertionMacros.h"

namespace UE::Online::Trace::Test
{

FScopedTestTraceProvider::FScopedTestTraceProvider()
	: PreviousProvider(SetTraceProvider(&Recorder))
{
	// SetTraceProvider refuses, and returns the installed provider, when called from a provider callback.
	checkf(GetTraceProvider() == &Recorder, TEXT("A test trace provider could not install its recorder: create fixtures outside provider callbacks and scope visitors."));
}

FScopedTestTraceProvider::~FScopedTestTraceProvider()
{
	// The recorder checks, as it is destroyed after this, that no span it recorded is still live.
	ITraceProvider* const Replaced = SetTraceProvider(PreviousProvider);
	if (Replaced != &Recorder)
	{
		// Going on would leave a freed recorder installed, or install one later, and corrupt the tests that follow.
		LowLevelFatalError(TEXT("A test trace provider found a provider installed that is not its own recorder: end nested fixtures in reverse order, and remove a provider the test installed before its fixture ends."));
	}
}

} // UE::Online::Trace::Test
