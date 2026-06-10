// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"
#include "UAF/AnimNodes/UAFMakeAndCacheAdditivePoseNode.h"

#define UE_API UAFLAYERINGUNCOOKEDONLY_API

namespace UE::UAF::LayeringEditor
{
	struct FUAFLayeringEditorUtils
	{
		static UE_API FText GetAdditiveCounterpartLabel(EUAFMakeDynamicAdditivePoseRole LayerRole);
		static UE_API FText GetAdditiveCounterpartToolTip(EUAFMakeDynamicAdditivePoseRole LayerRole);
	};
}

#undef UE_API
