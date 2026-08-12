// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"
#include "LayeringUncookedOnlyTypes.h"
#include "UAF/AnimNodes/UAFMakeAndCacheAdditivePoseNode.h"

#define UE_API UAFLAYERINGUNCOOKEDONLY_API

namespace UE::UAF::LayeringEditor
{
	struct FUAFLayeringEditorUtils
	{
		static UE_API FText GetAdditiveCounterpartLabel(EUAFMakeDynamicAdditivePoseRole LayerRole);
		static UE_API FText GetAdditiveCounterpartToolTip(EUAFMakeDynamicAdditivePoseRole LayerRole);
		static UE_API bool IsProviderSupportedOnLayer(Layering::ESupportedLayers SupportedLayers, bool bIsBaseLayer);
	};
}

#undef UE_API
