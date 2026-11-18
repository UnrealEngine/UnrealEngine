// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"
#include "Widgets/SCompoundWidget.h"

class IPropertyHandle;
class IPropertyRowGenerator;

namespace UE::UAF::Layering
{
class SDefaultBlendProvider : public SCompoundWidget
{
public:
	SLATE_BEGIN_ARGS(SDefaultBlendProvider) {}
		SLATE_ARGUMENT(TSharedPtr<IPropertyRowGenerator>, RowGenerator)
	SLATE_END_ARGS()

	void Construct(const FArguments& InArgs);

private:
	// Finds the blend mode handle again, because the generator replaces its handles when it rebuilds its rows.
	void RefreshBlendModeHandle();

	// Only Blend layers use the rotation space.
	EVisibility GetBlendRotationSpaceVisibility() const;

	TSharedPtr<IPropertyRowGenerator> RowGenerator;
	TSharedPtr<IPropertyHandle> BlendModeHandle;
};
}
