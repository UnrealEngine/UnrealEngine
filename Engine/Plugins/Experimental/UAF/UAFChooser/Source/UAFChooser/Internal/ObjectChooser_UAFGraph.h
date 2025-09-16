// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"
#include "IObjectChooser.h"
#include "Factory/AnimNextFactoryParams.h"
#include "ObjectChooser_UAFGraph.generated.h"

#define UE_API CHOOSER_API

USTRUCT(DisplayName = "UAFGraph", Meta = (ResultType = "Object", Category = "Basic", Tooltip = "A asset that can produce a UAF Graph"))
struct FUAFGraphChooser : public FObjectChooserBase
{
	GENERATED_BODY()
	
	// FObjectChooserBase interface
	virtual UObject* ChooseObject(FChooserEvaluationContext& Context) const final override;
	virtual EIteratorStatus IterateObjects(FChooserEvaluationContext& Context, FObjectChooserIteratorCallback Callback) const final override;

#if WITH_EDITOR
	virtual UObject* GetReferencedObject() const override { return Asset; }
#endif
	
	UPROPERTY(EditAnywhere, Category = "Parameters", meta=(GetAllowedClasses="/Script/UAFAnimGraph.AnimNextAnimGraphSettings:GetAllowedAssetClasses"))
	TObjectPtr<UObject> Asset;
	
	// Factory params for procedural graphs
	UPROPERTY(EditAnywhere, Category = "Parameters", meta=(FactorySourceProperty = "Asset"))
	FAnimNextFactoryParams Parameters;
	
};

#undef UE_API
