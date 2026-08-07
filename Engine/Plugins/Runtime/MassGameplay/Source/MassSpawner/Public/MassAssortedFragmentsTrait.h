// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once 

#include "MassEntityTraitBase.h"
#include "StructUtils/InstancedStruct.h"
#include "MassAssortedFragmentsTrait.generated.h"

/**
* Mass Agent Feature which appends a list of specified fragments.  
*/
UCLASS(MinimalAPI, meta=(DisplayName="Assorted Fragments"))
class UMassAssortedFragmentsTrait : public UMassEntityTraitBase
{
	GENERATED_BODY()

protected:

	MASSSPAWNER_API virtual void BuildTemplate(FMassEntityTemplateBuildContext& BuildContext, const UWorld& World) const override;

	UPROPERTY(Category="Mass", EditAnywhere, meta = (BaseStruct = "/Script/MassCore.MassFragment", ExcludeBaseStruct))
	TArray<FInstancedStruct> Fragments;

	UPROPERTY(Category="Mass", EditAnywhere, meta = (BaseStruct = "/Script/MassCore.MassTag", ExcludeBaseStruct))
	TArray<FInstancedStruct> Tags;
};
