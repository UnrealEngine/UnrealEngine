// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Containers/Array.h"
#include "Containers/Map.h"
#include "Containers/UnrealString.h"
#include "UAF/AnimNodeCore/UAFAnimNodeDesc.h"
#include "UAF/AnimNodeCore/UAFModifierAnimNodeDesc.h"

#include "UAFLayerStackModifiersTests.generated.h"

struct FUAFAssetInstance;

namespace UE::UAF::Tests::LayerStackModifiers
{
	struct FStackModifierTrace
	{
		TArray<FString> Events;
		TMap<FString, FUAFAssetInstance*> BuildOwners;
		TMap<FString, FUAFAssetInstance*> UpdateOwners;
	};

	// Leaf node that records its Build and PreUpdate/PostUpdate into a shared trace.
	USTRUCT(meta = (Hidden))
	struct FUAFTestStackTraceLeafDesc : public FUAFAnimNodeDesc
	{
		GENERATED_BODY()

		FString Tag;
		FStackModifierTrace* Trace = nullptr;

		virtual FUAFAnimNodePtr CreateInstance(FUAFAnimGraphUpdateContext& Context) const override;
	};

	// Modifier node that records its Build, PreUpdate, PostUpdate, and variables owner into a shared trace.
	USTRUCT(meta = (Hidden))
	struct FUAFTestStackTraceModifierDesc : public FUAFModifierAnimNodeDesc
	{
		GENERATED_BODY()

		FString Tag;
		FStackModifierTrace* Trace = nullptr;

		virtual FUAFAnimNodePtr CreateInstance(FUAFAnimGraphUpdateContext& Context) const override;
	};
}
