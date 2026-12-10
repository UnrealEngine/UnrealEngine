// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "MassMovableVisualizationTrait.h"
#include "MassEntityTemplateRegistry.h"
#include "VisualizationTraitSubsystemUtils.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(MassMovableVisualizationTrait)


void UMassMovableVisualizationTrait::BuildTemplate(FMassEntityTemplateBuildContext& BuildContext, const UWorld& World) const
{
	if (!UE::Mass::Representation::Private::ShouldBuildVisualization(BuildContext, bAllowServerSideVisualization)
		&& !BuildContext.IsInspectingData())
	{
		return;
	}

	for (FMassStaticMeshInstanceVisualizationMeshDesc& MeshDesc : StaticMeshInstanceDesc.Meshes)
	{
		MeshDesc.Mobility = EComponentMobility::Movable;
	}

	Super::BuildTemplate(BuildContext, World);
}
