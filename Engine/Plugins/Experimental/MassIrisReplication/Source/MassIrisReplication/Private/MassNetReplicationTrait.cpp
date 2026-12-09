// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "MassNetReplicationTrait.h"
#include "MassNetFragments.h"
#include "MassEntityTemplate.h"
#include "MassEntityTemplateRegistry.h"
#include "Mass/EntityUtils.h"
#include "MassWorldUtils.h"
#include "Mass/EntityFragments.h"
#include "Engine/World.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(MassNetReplicationTrait)

UMassNetReplicationTrait::UMassNetReplicationTrait()
{
	// Default: run on all net modes. Designers can restrict to Server-only via the
	// inherited ValidTargetConfig property in the editor if needed.
	ValidTargetConfig = EProcessorExecutionFlags::Server | EProcessorExecutionFlags::Client;
}

void UMassNetReplicationTrait::BuildTemplate(FMassEntityTemplateBuildContext& BuildContext, const UWorld& World) const
{
	// Replication is meaningless in standalone (no networking).
	// But always proceed when the editor is inspecting data - this populates the
	// fragment type list shown in the entity config UI.
	if (BuildContext.IsTargetNetMode(NM_Standalone) && !BuildContext.IsInspectingData())
	{
		return;
	}

	// - Per-entity fragments -

	// The replication fragment: holds proxy index, schema ID, Iris registration flag.
	BuildContext.AddFragment<FMassNetReplicationFragment>();

	// Tag that marks entities for replication processor queries.
	BuildContext.AddTag<FMassNetReplicatedTag>();

	// Entities need a transform for world location (used by Iris spatial filter).
	BuildContext.RequireFragment<FTransformFragment>();

	// Note: FMassNetworkIDFragment (for actor-entity binding via UMassAgentComponent) is added
	// by UMassNetActorReplicationTrait in the MassIrisRepresentationReplication companion
	// plugin. Use that trait INSTEAD of this one when you want replicated actors to bind to
	// client entities. Fragment-only replication doesn't need it.

	// Guidance: on dedicated servers, LOD-gated simulation requires FMassDistanceLODProcessorTag,
	// which is only added by visualization traits with bAllowServerSideVisualization=true.
	// Without it, UMassDistanceLODProcessor won't drive LOD for these entities, and
	// variable-rate ticking may keep them at Off LOD indefinitely.
	if (BuildContext.IsTargetNetMode(NM_DedicatedServer))
	{
		UE_LOGF(LogMassIrisReplication, Log
			, "[ReplicationTrait] BuildTemplate on DedicatedServer - distance LOD requires "
				 "FMassDistanceLODProcessorTag (from a visualization trait with "
				 "bAllowServerSideVisualization=true). Without it, entities may remain at Off LOD.");
	}

	// - Const shared fragment (replication config) -

	// FMassNetReplicationFragment::SchemaId (per-entity) stays at 0 until the first entity encounter,
	// when UMassNetRegistrationProcessor resolves the full archetype composition.
	// (We can't scan other traits' fragments here because BuildTemplate ordering is undefined.)
	FMassNetSchemaFragment SchemaConfig;
	SchemaConfig.ReplicationConfig = ReplicationConfig;

	UE_LOGF(LogMassIrisReplication, Log
		, "[ReplicationTrait::BuildTemplate] Cfg: CullDistance=%.1f StaticPriority=%.3f PrioritizerProfile=%ls (trait=%ls)"
		, ReplicationConfig.CullDistance, ReplicationConfig.StaticPriority
		, *ReplicationConfig.PrioritizerProfile.ToString(), *GetFullName());

	// Store the template ID's raw components so the registration processor can
	// pass them through to the Iris creation header for client-side template-based spawning.
	const FMassEntityTemplateID TemplateID = BuildContext.GetTemplateID();
	if (TemplateID.IsValid())
	{
		// Direct accessors - reflection (FindPropertyByName(TEXT("ConfigGuid"))) silently
		// returns null on field rename, leaving SchemaConfig at default and pushing
		// PostInstantiation down the profile-based-spawning fallback path.
		SchemaConfig.TemplateConfigGuid = TemplateID.GetConfigGuid();
		SchemaConfig.TemplateFlavorHash = TemplateID.GetFlavorHash();

		UE_LOGF(LogMassIrisReplication, Log
			, "UMassNetReplicationTrait::BuildTemplate: TemplateID=%ls ConfigGuid=%ls FlavorHash=%u"
			, *TemplateID.ToString(), *SchemaConfig.TemplateConfigGuid.ToString(), SchemaConfig.TemplateFlavorHash);
	}

	// EntityManager exists in both runtime and investigation worlds.
	// GetOrCreateConstSharedFragment deduplicates by CRC - identical configs share memory.
	FMassEntityManager& EntityManager = UE::Mass::Utils::GetEntityManagerChecked(World);
	FConstSharedStruct SharedSchema = EntityManager.GetOrCreateConstSharedFragment(SchemaConfig);
	BuildContext.AddConstSharedFragment(SharedSchema);
}

bool UMassNetReplicationTrait::ValidateTemplate(const FMassEntityTemplateBuildContext& BuildContext, const UWorld& World
	, FAdditionalTraitRequirements& OutTraitRequirements) const
{
	if (!Super::ValidateTemplate(BuildContext, World, OutTraitRequirements))
	{
		return false;
	}

	// FTransformFragment is required for the entity's world location (used by the Iris spatial
	// relevancy/culling filter). 
	OutTraitRequirements.Add(FTransformFragment::StaticStruct());

	return true;
}
