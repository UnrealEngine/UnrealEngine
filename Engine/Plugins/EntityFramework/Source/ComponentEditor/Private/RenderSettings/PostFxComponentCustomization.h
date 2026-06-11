// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "IDetailCustomization.h"

class FPostFxComponentCustomization : public IDetailCustomization
{
public:
	static TSharedRef<IDetailCustomization> MakeInstance()
	{
		return MakeShared<FPostFxComponentCustomization>();
	}
	virtual void CustomizeDetails(IDetailLayoutBuilder& Detail) override;
};
