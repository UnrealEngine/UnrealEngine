// Copyright Epic Games, Inc. All Rights Reserved.
#include "MassNavMeshNavigationTrait.h"
#include "MassEntityTemplateRegistry.h"
#include "MassEntityUtils.h"
#include "MassNavMeshNavigationFragments.h"

void UMassNavMeshNavigationTrait::BuildTemplate(FMassEntityTemplateBuildContext& BuildContext, const UWorld& World) const
{
	BuildContext.AddFragment<FMassNavMeshCachedPathFragment>();
	BuildContext.AddFragment<FMassNavMeshShortPathFragment>();
}
