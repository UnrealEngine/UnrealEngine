// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

// Included first, so this file also shows the header compiles on its own.
#include "Online/Trace/TraceTypes.h"

#include "TestHarness.h"

namespace UE::Online::Trace
{

TEST_CASE("EAttributeSensitivity - a class nobody set is Unclassified, which providers drop", "[OnlineTracing][TraceTypes]")
{
	const EAttributeSensitivity NotSet{};
	CHECK(NotSet == EAttributeSensitivity::Unclassified);
	CHECK(NotSet != EAttributeSensitivity::None);
}

} // UE::Online::Trace
