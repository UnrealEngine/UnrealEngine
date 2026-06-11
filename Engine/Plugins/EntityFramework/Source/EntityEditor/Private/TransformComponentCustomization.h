// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "EntityComponentCustomization.h"

namespace UE::SceneGraph
{
	class FTransformComponentCustomization : public FEntityComponentCustomization
	{
	public:
		static TSharedRef<IDetailCustomization> MakeInstance();
		virtual ~FTransformComponentCustomization() override;
		virtual void CustomizeDetails(IDetailLayoutBuilder& Detail) override;

	private:
		FDelegateHandle OnObjectPropertyChangedHandle;
	};
}
