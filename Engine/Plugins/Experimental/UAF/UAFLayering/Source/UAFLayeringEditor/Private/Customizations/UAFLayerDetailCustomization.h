// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "IDetailCustomization.h"
#include "Templates/SharedPointer.h"

class IDetailLayoutBuilder;

namespace UE::UAF::LayeringEditor
{
	//Detail customization for UUAFLayer.
	class FUAFLayerDetailCustomization : public IDetailCustomization
	{
	public:
		static TSharedRef<IDetailCustomization> MakeInstance();

		// IDetailCustomization
		virtual void CustomizeDetails(IDetailLayoutBuilder& DetailBuilder) override;
	};
}
