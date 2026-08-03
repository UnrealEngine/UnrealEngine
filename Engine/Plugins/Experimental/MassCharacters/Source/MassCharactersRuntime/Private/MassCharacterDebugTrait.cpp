// Copyright Epic Games, Inc. All Rights Reserved.

#include "MassCharacterDebugTrait.h"

#include "MassEntityTemplateRegistry.h"
#include "MassEntityUtils.h"
#include "MassEntityWorldUtils.h"

void UMassCharacterDebugVisualizationTrait::BuildTemplate(FMassEntityTemplateBuildContext& BuildContext, const UWorld& World) const
{
	FMassCharacterDebugVisualizationParameters Params;
	Params.BoxSize = BoxSize;

	FMassEntityManager& EntityManager = UE::Mass::Utils::GetEntityManagerChecked(World);
	const FConstSharedStruct ParamsFragment = EntityManager.GetOrCreateConstSharedFragment(Params);
	BuildContext.AddConstSharedFragment(ParamsFragment);
}
