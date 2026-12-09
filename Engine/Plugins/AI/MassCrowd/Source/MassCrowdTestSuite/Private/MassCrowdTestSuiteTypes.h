// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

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
