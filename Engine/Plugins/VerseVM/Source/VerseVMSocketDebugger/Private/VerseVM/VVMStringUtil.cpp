// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#if WITH_VERSE_VM || defined(__INTELLISENSE__)

#include "VVMStringUtil.h"

#include "VerseVM/VVMUniqueString.h"

namespace Verse::SocketDebugger
{
FString ToString(VUniqueString& Arg)
{
	return FString{Arg.AsStringView()};
}

FString ToString(int32 Arg)
{
	TStringBuilder<16> Builder;
	Builder << Arg;
	return Builder.ToString();
}
} // namespace Verse::SocketDebugger

#endif
