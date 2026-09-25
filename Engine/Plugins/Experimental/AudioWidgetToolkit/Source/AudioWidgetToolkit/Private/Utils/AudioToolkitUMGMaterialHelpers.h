// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Types/SlateEnums.h"

#include <initializer_list>

class UMaterialInstanceDynamic;
class UObject;
struct FSlateBrush;

namespace UE::Audio::WidgetToolkit::UMGMaterialHelpers
{
	// Wraps a material brush's material in a per-widget dynamic instance, reusing the existing
	// instance when its parent still matches. Returns null for texture or empty brushes.
	// Shared by every UMG widget that feeds dynamic instances to its slate widget's fill layers.
	UMaterialInstanceDynamic* WrapBrushMaterial(FSlateBrush& InOutBrush, UMaterialInstanceDynamic* const InExistingInstance, UObject* const InOuter);

	// Pushes the orientation into each given instance's "Horizontal" scalar parameter, the shared
	// fill-material contract (1 = horizontal, 0 = vertical). Null entries are skipped.
	void SetHorizontalMaterialParameter(std::initializer_list<UMaterialInstanceDynamic*> InInstances, EOrientation InOrientation);
}
