// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "IDetailCustomization.h"

class FRenderSettingsVolumeComponentCustomization : public IDetailCustomization
{
public:
	static TSharedRef<IDetailCustomization> MakeInstance()
	{
		return MakeShared<FRenderSettingsVolumeComponentCustomization>();
	}
	virtual void CustomizeDetails(IDetailLayoutBuilder& Detail) override;
};
