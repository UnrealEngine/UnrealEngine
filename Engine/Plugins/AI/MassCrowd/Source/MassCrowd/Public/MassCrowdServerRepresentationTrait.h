// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once 

#include "MassEntityTraitBase.h"
#include "MassRepresentationFragments.h"
#include "GameFramework/Actor.h"
#include "MassCrowdServerRepresentationTrait.generated.h"


UCLASS(MinimalAPI, meta=(DisplayName="Crowd Server Representation"))
class UMassCrowdServerRepresentationTrait : public UMassEntityTraitBase
{
	GENERATED_BODY()

	MASSCROWD_API UMassCrowdServerRepresentationTrait();

protected:

	MASSCROWD_API virtual void BuildTemplate(FMassEntityTemplateBuildContext& BuildContext, const UWorld& World) const override;
	MASSCROWD_API virtual bool ValidateTemplate(const FMassEntityTemplateBuildContext& BuildContext, const UWorld& World
		, FAdditionalTraitRequirements& OutTraitRequirements) const override;

	/** Actor class of this agent when spawned on server */
	UPROPERTY(EditAnywhere, Category = "Mass|Visual")
	TSubclassOf<AActor> TemplateActor;

	/** Configuration parameters for the representation processor */
	UPROPERTY(EditAnywhere, Category = "Mass|Visual")
	FMassRepresentationParameters Params;
};
