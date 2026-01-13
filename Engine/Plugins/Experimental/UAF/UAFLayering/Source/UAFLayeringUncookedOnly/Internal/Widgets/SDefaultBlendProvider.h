// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"
#include "ISinglePropertyView.h"
#include "Widgets/SCompoundWidget.h"

namespace UE::UAF::Layering
{
	class FDefaultLayerBlendStructureDataProvider;
}

class ISinglePropertyView;
class UUAFLayer;

namespace UE::UAF::Layering
{
class SDefaultBlendProvider : public SCompoundWidget
{
public:
	SLATE_BEGIN_ARGS(SDefaultBlendProvider) {}
		SLATE_ARGUMENT(UUAFLayer*, Layer)
	SLATE_END_ARGS()

	/** Constructs this widget with InArgs */
	void Construct(const FArguments& InArgs);
	
private:
	TSharedPtr<ISinglePropertyView> GenerateSinglePropertyView(const FName PropertyName, const TSharedRef<FDefaultLayerBlendStructureDataProvider> StructDataProvider, const FSinglePropertyParams& Params) const;
	
private:
	TWeakObjectPtr<UUAFLayer> WeakLayer = nullptr;
};

}
