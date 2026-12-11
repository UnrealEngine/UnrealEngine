// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "IDetailCustomization.h"
#include "Templates/SharedPointer.h"

class IDetailLayoutBuilder;
class IPropertyHandle;

/**
 * Details of UCharacterTattooBuilderLayerProperties (the selected tattoo layer). Shows the common layer fields, hides the
 * fields of the other kind and the identity fields (Id, Kind), and replaces the UV placement struct with numeric rows:
 * centre U/V, size W/H (height follows the width and vice versa when the layer's ratio is locked) and rotation. Stamps: size
 * W/H in cm (same ratio rule), rotation, depth, min facing and scope, the anchor surface read-only, and a "re-anchor in viewport"
 * hint when the anchor does not resolve on the current body. Every section is a details category (collapsible; the details view
 * remembers the expansion).
 */
class FCharacterTattooBuilderLayerPropertiesCustomization : public IDetailCustomization
{
public:
	static TSharedRef<IDetailCustomization> MakeInstance();

	//~Begin IDetailCustomization interface
	virtual void CustomizeDetails(IDetailLayoutBuilder& DetailBuilder) override;
	//~End IDetailCustomization interface

	/** Size after editing one axis (InAxis 0 = W, 1 = H) to InValue; the other axis follows when bInLocked. */
	static FVector2D ResizeAxis(const FVector2D& InSize, int32 InAxis, double InValue, bool bInLocked);

private:
	static void CustomizeStamp(IDetailLayoutBuilder& DetailBuilder, const TSharedRef<IPropertyHandle>& InLayerHandle);
};
