// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Types/SlateEnums.h"

#include <initializer_list>

#define UE_API AUDIOWIDGETTOOLKIT_API

class UMaterialInstanceDynamic;
class UObject;
struct FSlateBrush;

namespace UE::Audio::WidgetToolkit::UMGMaterialHelpers
{
	// Wraps a material brush's material in a per-widget dynamic instance, reusing the existing
	// instance when its parent still matches. Returns null for texture or empty brushes.
	UE_API UMaterialInstanceDynamic* WrapBrushMaterial(FSlateBrush& InOutBrush, UMaterialInstanceDynamic* const InExistingInstance, UObject* const InOuter);

	// Pushes the orientation into each given instance's "Horizontal" scalar parameter, the shared
	// fill-material contract (1 = horizontal, 0 = vertical). Null entries are skipped.
	UE_API void SetHorizontalMaterialParameter(std::initializer_list<UMaterialInstanceDynamic*> InInstances, EOrientation InOrientation);
}

#undef UE_API
