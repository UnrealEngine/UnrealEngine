// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Containers/Array.h"
#include "Containers/UnrealString.h"
#include "Templates/Function.h"
#include "UObject/NameTypes.h"

class UMetaSoundNodeClassListAsyncResult;
struct FMetaSoundNodeClassInfo;

namespace Metasound::Frontend
{
	struct FMetaSoundClassInfo;
}

namespace Metasound::Editor::NodeClass
{
	using FFinishListing = TUniqueFunction<TArray<FMetaSoundNodeClassInfo>(TArray<FMetaSoundNodeClassInfo>&&)>;

	/** Completes before return if the listing is ready, else on a later tick. */
	UMetaSoundNodeClassListAsyncResult* StartListing(FFinishListing&& Finish = nullptr);

	bool IsAddable(const Frontend::FMetaSoundClassInfo& Info);

	/**
	 * Segment text, empty for none. "None" reads as a real name, and every variantless class would
	 * match "one".
	 */
	FString SegmentName(FName Segment);
}
