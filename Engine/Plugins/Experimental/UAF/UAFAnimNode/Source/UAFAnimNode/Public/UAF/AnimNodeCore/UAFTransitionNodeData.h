// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"

#include "UAFTransitionNodeData.generated.h"

#define UE_API UAFANIMNODE_API

namespace UE::UAF
{
	class FUAFAnimGraphUpdateContext;
	class FUAFAnimNode;

	/**
	 * FUAFTransitionNodeData
	 *
	 * Base structure for blend transition shared data
	 */
	USTRUCT()
	struct FUAFTransitionNodeData
	{
		GENERATED_BODY()

		virtual ~FUAFTransitionNodeData() = default;

		UE_API virtual TSharedPtr<FUAFAnimNode> CreateInstance(FUAFAnimGraphUpdateContext& Context, TSharedPtr<FUAFAnimNode> Source, TSharedPtr<FUAFAnimNode> Target) const;
	};
}

#undef UE_API
