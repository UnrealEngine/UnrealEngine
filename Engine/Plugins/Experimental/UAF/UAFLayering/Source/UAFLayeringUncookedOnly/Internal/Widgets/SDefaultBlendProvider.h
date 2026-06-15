// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"
#include "Widgets/SCompoundWidget.h"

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
};
}
