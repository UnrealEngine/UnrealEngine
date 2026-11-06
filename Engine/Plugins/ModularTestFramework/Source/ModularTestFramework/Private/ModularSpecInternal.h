// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Containers/Array.h"
#include "Containers/UnrealString.h"

namespace UE::MTF::Private
{
	// True while an It declared inside the scope is still enabled and undispatched; paths compare as dispatch does, ignoring case.
	bool HasRemainingMember(const TArray<FString>& MemberPaths, const TArray<FString>& RemainingEnabledPaths);
}
