// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"
#include "UAF/AnimNodeCore/UAFAnimNode.h"

#include "UAFTransitionDesc.generated.h"

#define UE_API UAFANIMNODE_API

namespace UE::UAF
{
	/**
	 * FUAFTransitionDesc
	 *
	 * Base structure for blend transition shared data
	 */
	USTRUCT(BlueprintType, meta=(Hidden, ShowTooltip=true))
	struct FUAFTransitionDesc
	{
		GENERATED_BODY()

		virtual ~FUAFTransitionDesc() = default;

		[[nodiscard]] UE_API virtual FUAFAnimNodePtr CreateInstance(FUAFAnimGraphUpdateContext& Context, FUAFAnimNodePtr Source, FUAFAnimNodePtr Target) const;

		// The length of the blend in seconds.
		//
		// Read this length before you create the transition. For example, to make a blend out stop at
		// the last frame of an asset, use the length to calculate when to start the blend.
		//
		// A value of zero shows that the length is not known or it is instantaneous.
		[[nodiscard]] virtual float GetDuration(FUAFAnimGraphUpdateContext& Context) const { return 0.0f; }
	};
}

#undef UE_API
