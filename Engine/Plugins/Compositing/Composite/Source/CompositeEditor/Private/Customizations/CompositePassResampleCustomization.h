// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CompositePassBaseCustomization.h"
#include "IDetailCustomization.h"
#include "Templates/SharedPointer.h"

/**
 * Customization for UCompositePassResample that gives its TargetResolution property the shared
 * resolution preset picker and aspect ratio lock.
 */
class FCompositePassResampleCustomization : public FCompositePassBaseCustomization
{
public:
	[[nodiscard]] static TSharedRef<IDetailCustomization> MakeInstance();

	virtual void CustomizeDetails(IDetailLayoutBuilder& DetailLayout) override;
};

