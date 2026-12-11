// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "LandscapeMaterialConstants.h"

namespace UE::Landscape
{
	FName GetVisibilityLayerName()
	{
		static const FName Name(TEXT("__LANDSCAPE_VISIBILITY__"));
		return Name;
	}
}
