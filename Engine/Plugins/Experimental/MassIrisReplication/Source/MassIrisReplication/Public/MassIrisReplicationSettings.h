// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "MassSettings.h"
#include "StructUtils/InstancedStruct.h"
#include "MassIrisReplicationSettings.generated.h"

#define UE_API MASSIRISREPLICATION_API

/**
 * Project-level settings for the MassIrisReplication (MIR) plugin. The general home for MIR
 * project configuration; today it carries the replication exclusion / ReplicateOnce lists
 * consulted by FMassNetProfileBuilder at schema-build time, and is the place to add further
 * MIR-wide settings.
 *
 * The exclusion / ReplicateOnce lists let a project opt fragments and fragment properties out of
 * replication - or mark them ReplicateOnce - WITHOUT editing the fragment source, which is the
 * only way to special-case core engine fragments (e.g. FTransformFragment) a project does not own.
 * The lists are parsed once per process, at the first profile build (see MassNetReplicationExclusions.cpp);
 * later edits take effect after a restart. In the editor that means restarting the editor: every PIE session
 * reuses the first snapshot. Mass.Iris.PrintReplicationExclusions shows the latched table.
 *
 * IMPORTANT: the exclusion lists are part of the replication wire contract. They change the
 * auto-built schema layout, hence the SchemaId; server and client MUST share the same values. A
 * divergence surfaces as a SchemaId mismatch (hard connection reject), never silent corruption.
 *
 * Auto-registers under Project Settings > Mass (UMassModuleSettings), backed by DefaultMass.ini.
 */
UCLASS(MinimalAPI, config = Mass, defaultconfig, DisplayName = "Mass Iris Replication", meta = (PythonType))
class UMassIrisReplicationSettings : public UMassModuleSettings
{
	GENERATED_BODY()

public:
	/**
	 * Whole fragment types never replicated (dropped from the auto-scan entirely). Server-side
	 * decision: an excluded fragment is absent from the profile, so its type is never sent and
	 * the client never scans it.
	 *
	 * Picked by type from a base-filtered dropdown of FMassFragment derivatives (FMassFragment itself excluded).
	 * Sparse fragments are selectable but currently have no effect: archetype creation strips sparse elements, so they never reach the schema.
	 * Only the chosen struct type is used - these entries hold no instance data. Empty/unset entries are ignored;
	 * entries of any other struct type are ignored with a warning.
	 */
	UPROPERTY(EditAnywhere, config, Category = "Replication Exclusions"
		, meta = (BaseStruct = "/Script/MassCore.MassFragment", ExcludeBaseStruct))
	TArray<FInstancedStruct> ExcludedFragments;

	/**
	 * Specific fields dropped from replication (additive to UPROPERTY(NotReplicated) / CPF_RepSkip,
	 * which keeps working in-code). Reaches properties on fragments you cannot annotate.
	 *
	 * Entry form: "FragmentType::PropertyName". The fragment part accepts both the C++ name with the
	 * leading type prefix and the prefix-less reflection name ("FTransformFragment" and
	 * "TransformFragment" both resolve - the parser registers both forms as keys); the property name
	 * is matched verbatim. See MassNetReplicationExclusions.cpp (FragmentNameCandidates) for the rule.
	 */
	UPROPERTY(EditAnywhere, config, Category = "Replication Exclusions")
	TArray<FString> ExcludedProperties;

	/**
	 * Specific fields shipped ONCE in the creation header at spawn instead of every frame in the
	 * per-entity state slot (ReplicateOnce). For constant-after-spawn values (cosmetic id, team,
	 * seed). This is the only way to mark ReplicateOnce - there is no dedicated UPROPERTY keyword.
	 *
	 * Entry form: "FragmentType::PropertyName" (same matching as ExcludedProperties). Does not
	 * apply to custom-serialized fragments (opaque slot) - such an entry is ignored with a Warning.
	 */
	UPROPERTY(EditAnywhere, config, Category = "Replication Exclusions")
	TArray<FString> ReplicateOnceProperties;

	//~ Begin UObject Interface
#if WITH_EDITOR
	UE_API virtual void PostEditChangeProperty(FPropertyChangedEvent& PropertyChangedEvent) override;
#endif
	UE_API virtual void PostReloadConfig(FProperty* PropertyThatWasLoaded) override;
	//~ End UObject Interface

private:
	/** Warns when the lists no longer match the latched exclusion snapshot; they feed the wire contract, so only a restart applies them. */
	void WarnIfExclusionSnapshotStale(const TCHAR* ChangeSource) const;
};

#undef UE_API
