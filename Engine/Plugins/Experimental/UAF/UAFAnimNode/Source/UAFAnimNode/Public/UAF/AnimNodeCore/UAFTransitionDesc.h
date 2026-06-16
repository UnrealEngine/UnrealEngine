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
	USTRUCT(meta=(Hidden, ShowTooltip=true))
	struct FUAFTransitionDesc
	{
		GENERATED_BODY()

		virtual ~FUAFTransitionDesc() = default;

		[[nodiscard]] UE_API virtual FUAFAnimNodePtr CreateInstance(FUAFAnimGraphUpdateContext& Context, FUAFAnimNodePtr Source, FUAFAnimNodePtr Target) const;
	};
}

#undef UE_API
