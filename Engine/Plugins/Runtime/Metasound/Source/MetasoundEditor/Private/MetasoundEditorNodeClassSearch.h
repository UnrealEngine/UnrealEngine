// Copyright Epic Games, Inc. All Rights Reserved.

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
