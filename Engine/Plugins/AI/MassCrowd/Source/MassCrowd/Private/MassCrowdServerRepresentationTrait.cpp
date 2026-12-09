// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "MassCrowdServerRepresentationTrait.h"
#include "Mass/EntityManager.h"
#include "MassEntityTemplateRegistry.h"
#include "MassCrowdRepresentationSubsystem.h"
#include "MassCrowdRepresentationActorManagement.h"
#include "MassActorSubsystem.h"
#include "Mass/EntityUtils.h"
#include "MassWorldUtils.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(MassCrowdServerRepresentationTrait)


UMassCrowdServerRepresentationTrait::UMassCrowdServerRepresentationTrait()
{
	Params.RepresentationActorManagementClass = UMassCrowdRepresentationActorManagement::StaticClass();
	Params.LODRepresentation[EMassLOD::High] = EMassRepresentationType::HighResSpawnedActor;
	Params.LODRepresentation[EMassLOD::Medium] = EMassRepresentationType::None;
	Params.LODRepresentation[EMassLOD::Low] = EMassRepresentationType::None;
	Params.LODRepresentation[EMassLOD::Off] = EMassRepresentationType::None;
	Params.bKeepLowResActors = false;
	Params.bKeepActorExtraFrame = false;
	Params.bSpreadFirstVisualizationUpdate = false;
	Params.WorldPartitionGridNameContainingCollision = NAME_None;
	Params.NotVisibleUpdateRate = 0.5f;
}

void UMassCrowdServerRepresentationTrait::BuildTemplate(FMassEntityTemplateBuildContext& BuildContext, const UWorld& World) const
{
	// This should only be ran on NM_DedicatedServer network mode
	if (!BuildContext.IsTargetNetMode(NM_DedicatedServer) && !BuildContext.IsInspectingData())
	{
		return;
	}
	
	BuildContext.RequireFragment<FMassViewerInfoFragment>();
	BuildContext.RequireFragment<FTransformFragment>();
	BuildContext.RequireFragment<FMassActorFragment>();

	FMassEntityManager& EntityManager = UE::Mass::Utils::GetEntityManagerChecked(World);

	UMassCrowdRepresentationSubsystem* RepresentationSubsystem = World.GetSubsystem<UMassCrowdRepresentationSubsystem>();
	// a validation run builds the rest of the composition; ValidateTemplate fails it for the missing subsystem
	check(RepresentationSubsystem || !BuildContext.IsBuildingForRuntime());

	FMassRepresentationSubsystemSharedFragment SubsystemSharedFragment;
	if (BuildContext.IsBuildingForRuntime() && RepresentationSubsystem)
	{
		// Runtime builds only: the subsystem is what the fragment binds the template to, and a Validation or Inspection
		// build leaves it unbound. SetRepresentationSubsystem takes a TNotNull, so only set it when valid.
		SubsystemSharedFragment.SetRepresentationSubsystem(RepresentationSubsystem);
	}
	FSharedStruct SubsystemFragment = EntityManager.GetOrCreateSharedFragment(SubsystemSharedFragment);
	BuildContext.AddSharedFragment(SubsystemFragment);

	FConstSharedStruct ParamsFragment = EntityManager.GetOrCreateConstSharedFragment(Params);
	ParamsFragment.Get<const FMassRepresentationParameters>().ComputeCachedValues();
	BuildContext.AddConstSharedFragment(ParamsFragment);

	FMassRepresentationFragment& RepresentationFragment = BuildContext.AddFragment_GetRef<FMassRepresentationFragment>();
	RepresentationFragment.StaticMeshDescHandle = FStaticMeshInstanceVisualizationDescHandle();
	if (BuildContext.IsBuildingForRuntime() && RepresentationSubsystem)
	{
		RepresentationFragment.HighResTemplateActorIndex = TemplateActor.Get() ? RepresentationSubsystem->FindOrAddTemplateActor(TemplateActor.Get()) : INDEX_NONE;
	}
	RepresentationFragment.LowResTemplateActorIndex = INDEX_NONE;

	BuildContext.AddFragment<FMassRepresentationLODFragment>();

	// @todo figure out if this chunk fragment is really needed?
	BuildContext.AddChunkFragment<FMassVisualizationChunkFragment>();
}

bool UMassCrowdServerRepresentationTrait::ValidateTemplate(const FMassEntityTemplateBuildContext& BuildContext, const UWorld& World
	, FAdditionalTraitRequirements& OutTraitRequirements) const
{
	bool bValid = Super::ValidateTemplate(BuildContext, World, OutTraitRequirements);
	// the subsystem is needed where BuildTemplate registers with it: a dedicated server target, outside the inspection
	// world, which has no subsystems by design
	if (BuildContext.IsTargetNetMode(NM_DedicatedServer) && !BuildContext.IsInspectingData()
		&& World.GetSubsystem<UMassCrowdRepresentationSubsystem>() == nullptr)
	{
		UE_LOGF(LogMass, Error, "%ls: UMassCrowdRepresentationSubsystem not found in %ls", *GetName(), *World.GetName());
		bValid = false;
	}
	return bValid;
}
