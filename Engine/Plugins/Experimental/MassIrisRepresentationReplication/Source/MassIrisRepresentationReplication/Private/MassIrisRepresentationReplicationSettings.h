// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "MassSettings.h"
#include "MassIrisRepresentationReplicationSettings.generated.h"

/**
 * Settings for the MassIrisRepresentationReplication companion plugin.
 *
 * Currently carries only demonstration opt-ins for the example net fragment serializers shipped in
 * this module. These are NOT production wire-contract knobs for the core MassIrisReplication plugin;
 * they live here, alongside the example code they toggle, so the demo stays self-contained and the
 * core settings class is not polluted with example scaffolding.
 *
 * Auto-registers under Project Settings > Mass (UMassModuleSettings), backed by DefaultMass.ini.
 */
UCLASS(config = Mass, defaultconfig, DisplayName = "Mass Iris Representation Replication", meta = (PythonType))
class UMassIrisRepresentationReplicationSettings : public UMassModuleSettings
{
	GENERATED_BODY()

public:
	/**
	 * Registers the example transform serializer for FTransformFragment. OFF by default.
	 * FOR DEMONSTRATION ONLY.
	 *
	 * Process-wide: when true, EVERY MassIrisReplication entity whose archetype contains
	 * FTransformFragment replicates a quantized ~10-byte transform instead of the full FTransform.
	 * The serializer is registered globally by fragment type; there is no per-entity-config scoping.
	 *
	 * Part of the replication wire contract: changing it changes the SchemaId, so server and client
	 * builds MUST set it identically. A divergence is a SchemaId mismatch (hard reject), never silent
	 * corruption. Read once at startup; toggling at runtime needs a restart.
	 */
	UPROPERTY(EditAnywhere, config, Category = "Example Serializers")
	bool bRegisterExampleTransformSerializer = false;

	//~ Begin UObject Interface
#if WITH_EDITOR
	virtual void PostEditChangeProperty(FPropertyChangedEvent& PropertyChangedEvent) override;
#endif
	virtual void PostReloadConfig(FProperty* PropertyThatWasLoaded) override;
	//~ End UObject Interface

private:
	/** The serializer is never swapped live (that changes the SchemaId), so a flag that diverges from it waits on a restart. */
	void WarnIfRestartRequired() const;
};
