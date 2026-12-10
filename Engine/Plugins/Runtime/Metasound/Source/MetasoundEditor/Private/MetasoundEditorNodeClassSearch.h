// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Containers/Array.h"
#include "Containers/UnrealString.h"

struct FMetaSoundNodeClassInfo;

namespace Metasound::Editor::NodeClass
{
	struct FSearchArgs
	{
		FString Pattern;
		TArray<FString> Inputs;
		TArray<FString> Outputs;
		bool bIncludeNonAddable = false;
	};

	TArray<FMetaSoundNodeClassInfo> SearchNodeClasses(TArray<FMetaSoundNodeClassInfo>&& Classes, const FSearchArgs& Args);
}
