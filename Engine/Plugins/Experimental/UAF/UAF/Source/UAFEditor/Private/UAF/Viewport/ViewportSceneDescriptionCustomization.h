// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "IDetailCustomization.h"

class IDetailLayoutBuilder;

namespace UE::UAF::Editor
{

class FViewportSceneDescriptionCustomization : public IDetailCustomization
{
public:
	static TSharedRef<IDetailCustomization> MakeInstance();

private:
	virtual void CustomizeDetails(IDetailLayoutBuilder& DetailBuilder) override;
};

}
