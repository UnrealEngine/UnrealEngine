// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Containers/Array.h"
#include "Containers/UnrealString.h"

namespace UE::MTF::Private
{
	// True while an It declared inside the scope is still enabled and undispatched; paths compare as dispatch does, ignoring case.
	bool HasRemainingMember(const TArray<FString>& MemberPaths, const TArray<FString>& RemainingEnabledPaths);
}
