// Copyright Epic Games, Inc. All Rights Reserved.

#include "MassNetActorReplicationTrait.h"
#include "MassNetRepresentationActorManagement.h"
#include "MassNetRepresentationFragments.h"
#include "MassNetTypes.h"
#include "MassRepresentationFragments.h"
// FMassNetworkIDFragment lives in MassNetwork.
#include "MassNetworkFragments.h"
#include "MassActorSubsystem.h"
#include "MassEntityTemplateRegistry.h"
#include "Engine/World.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(MassNetActorReplicationTrait)

void UMassNetActorReplicationTrait::BuildTemplate(FMassEntityTemplateBuildContext& BuildContext, const UWorld& World) const
{
	// Super handles the core MassIrisReplication fragment-replication setup, including its
	// own (NM_Standalone && !IsInspectingData) early-return that still lets the editor
	// inspect fragments in standalone data-inspection mode.
	Super::BuildTemplate(BuildContext, World);

	const bool bIsInspecting = BuildContext.IsInspectingData();
	const bool bIsClient = World.IsNetMode(NM_Client);

	// FMassNetworkIDFragment is added unconditionally - it's harmless when networking is
	// inactive and its presence is what UMassAgentComponent::OnRep_NetID looks for.
	BuildContext.AddFragment<FMassNetworkIDFragment>();

	// Client tag + actor requirement on NM_Client or during data inspection. Inspection
	// inclusion lets the editor detail panel show these fragments on any net mode.
	if (bIsClient || bIsInspecting)
	{
		BuildContext.AddTag<FMassNetClientActorReplicatedTag>();
		BuildContext.RequireFragment<FMassActorFragment>();
	}
}

bool UMassNetActorReplicationTrait::ValidateTemplate(const FMassEntityTemplateBuildContext& BuildContext
	, const UWorld& World, FAdditionalTraitRequirements& OutTraitRequirements) const
{
	if (!Super::ValidateTemplate(BuildContext, World, OutTraitRequirements))
	{
		return false;
	}

	// We WANT the representation contract validated while authoring so a misconfigured config
	// fails in the editor instead of silently at PIE/runtime. Two authoring contexts reach here:
	//   - The editor "Validate" path (UMassEntityConfigAsset::ValidateEntityConfig ->
	//     FMassEntityConfig::ValidateEntityTemplate) runs against the editor world, which reports
	//     NM_Standalone but IsGameWorld()==false.
	//   - The data-investigation path sets IsInspectingData().
	// The ONLY case we skip is a genuine standalone *game* at runtime (networking off), where
	// actor-binding replication doesn't apply and the const shared fragment can legitimately be
	// left at a non-net configuration. Keying off NM_Standalone alone (the previous behavior)
	// also skipped the editor world, which is exactly why bad configs only surfaced at PIE.
	if (World.IsGameWorld() && World.IsNetMode(NM_Standalone))
	{
		return true;
	}

	const FMassRepresentationParameters* Params = BuildContext.GetConstSharedFragment<FMassRepresentationParameters>();
	if (!Params)
	{
		UE_LOG(LogMassIrisReplication, Error
			, TEXT("[NetActorReplicationTrait] FMassRepresentationParameters not found. Add a "
				 "visualization trait (e.g. UMassDistanceVisualizationTrait) BEFORE "
				 "UMassNetActorReplicationTrait in the entity config."));
		return false;
	}

	// Net-mode-INVARIANT: the actor management class must be MassIrisReplication-aware on every
	// role (server-side GetOrSpawnActor enables replication on spawned actors; client-side
	// GetOrSpawnActor suppresses local spawning of replicated actors). Because it's the same on
	// every role, it can be - and now is - validated in authoring contexts, so a wrong class
	// (e.g. the stock MassCrowdRepresentationActorManagement) fails the editor Validate pass
	// instead of escaping to PIE.
	const UClass* MgmtClass = Params->RepresentationActorManagementClass;
	if (!MgmtClass || !MgmtClass->IsChildOf(UMassNetRepresentationActorManagement::StaticClass()))
	{
		UE_LOG(LogMassIrisReplication, Error
			, TEXT("[NetActorReplicationTrait] FMassRepresentationParameters."
				 "RepresentationActorManagementClass must be UMassNetRepresentationActorManagement "
				 "(or a subclass). Got: %s. Set this on the visualization trait that contributes "
				 "FMassRepresentationParameters.")
			, MgmtClass ? *MgmtClass->GetName() : TEXT("null"));
		return false;
	}

	// Role-SPECIFIC: the ISM LOD baseline + bForce flag are only correct for a client-role
	// config. A server-role config legitimately keeps HighResActor at LOD 0 so the replicated
	// representation actor spawns (see the class header note on per-role configs - a single
	// FMassRepresentationParameters const shared fragment can't satisfy both roles). Authoring
	// contexts (editor world / data inspection) don't know the target role, so validating these
	// there would false-positive on server-role configs. They can only be checked once we know
	// we are actually a client at runtime.
	const bool bIsClient = World.IsNetMode(NM_Client);
	if (bIsClient)
	{
		if (!Params->bForceActorRepresentationForExternalActors)
		{
			UE_LOG(LogMassIrisReplication, Error
				, TEXT("[NetActorReplicationTrait] On NM_Client, "
					 "FMassRepresentationParameters.bForceActorRepresentationForExternalActors "
					 "must be true so replicated actors override the ISM LOD when they bind via "
					 "UMassAgentComponent. Set this on the visualization trait."));
			return false;
		}

		struct FClientLODRequirement
		{
			EMassLOD::Type LOD;
			EMassRepresentationType Required;
		};
		static const FClientLODRequirement ClientLodContract[] =
		{
			{ EMassLOD::High,   EMassRepresentationType::StaticMeshInstance },
			{ EMassLOD::Medium, EMassRepresentationType::StaticMeshInstance },
			{ EMassLOD::Low,    EMassRepresentationType::StaticMeshInstance },
			{ EMassLOD::Off,    EMassRepresentationType::None },
		};
		for (const FClientLODRequirement& Entry : ClientLodContract)
		{
			if (Params->LODRepresentation[Entry.LOD] != Entry.Required)
			{
				UE_LOG(LogMassIrisReplication, Error
					, TEXT("[NetActorReplicationTrait] On NM_Client, "
						 "FMassRepresentationParameters.LODRepresentation[%d] must be %s; got %s. "
						 "Set this on the visualization trait.")
					, static_cast<int32>(Entry.LOD)
					, *UEnum::GetValueAsString(Entry.Required)
					, *UEnum::GetValueAsString(Params->LODRepresentation[Entry.LOD]));
				return false;
			}
		}
	}

	return true;
}
