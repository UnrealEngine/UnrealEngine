// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"
#include "UAF/AnimNodeCore/UAFAnimNode.h"

#include "UAFLayerNodeDesc.generated.h"

#define UE_API UAFLAYERING_API

namespace UE::UAF::Layering
{
	// Base node desc struct for a layer node within a layer stack setup
	USTRUCT(meta = (Hidden))
	struct FUAFLayerNodeDesc
	{
		GENERATED_BODY()
	
		virtual ~FUAFLayerNodeDesc() = default;

		// Creates a new layer node instance based on the current node desc
		[[nodiscard]] UE_API virtual FUAFAnimNodePtr CreateInstance(FUAFAnimGraphUpdateContext& Context) const;
	};
}

#undef UE_API
