// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once 

#include "MassEntityTraitBase.h"
#include "MassNavMeshNavigationTrait.generated.h"

UCLASS(meta = (DisplayName = "NavMesh Navigation"))
class MASSNAVMESHNAVIGATION_API UMassNavMeshNavigationTrait : public UMassEntityTraitBase
{
	GENERATED_BODY()

protected:
	virtual void BuildTemplate(FMassEntityTemplateBuildContext& BuildContext, const UWorld& World) const override;
};
