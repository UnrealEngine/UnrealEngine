// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "MassEntityTraitBase.h"
#include "MassCrowdTestSuiteTypes.generated.h"

/** Adds what UMassCrowdServerRepresentationTrait requires from its neighbors: FTransformFragment, FMassActorFragment and FMassViewerInfoFragment. */
UCLASS(Hidden)
class UMassCrowdTestRepresentationRequirementsTrait : public UMassEntityTraitBase
{
	GENERATED_BODY()

protected:
	virtual void BuildTemplate(FMassEntityTemplateBuildContext& BuildContext, const UWorld& World) const override;
};
