// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Containers/Array.h"
#include "Containers/ContainerAllocationPolicies.h"
#include "MassSettings.h"
#include "MassGameplaySettings.generated.h"

enum class EProcessorExecutionFlags : uint8;


UCLASS(MinimalAPI, config = Mass, defaultconfig, DisplayName = "Mass Gameplay")
class UMassGameplaySettings : public UMassModuleSettings
{
	GENERATED_BODY()

public:

	UPROPERTY(EditAnywhere, config, Category = Debug, meta = (ConsoleVariable = "mass.debug.VLogSpawnLocations"))
	bool bLogSpawnLocations = true;

	/** Validating an entity config builds its template once for a standalone game, with the traits targeting Standalone. */
	UPROPERTY(EditAnywhere, config, Category = "Entity Config Validation")
	bool bValidateStandalone = true;

	/** Validating an entity config builds its template once for a dedicated server, with the traits targeting Server. */
	UPROPERTY(EditAnywhere, config, Category = "Entity Config Validation")
	bool bValidateDedicatedServer = true;

	/** Validating an entity config builds its template once for a client, with the traits targeting Client. */
	UPROPERTY(EditAnywhere, config, Category = "Entity Config Validation")
	bool bValidateClient = true;

	/**
	 * Validating an entity config builds its template once for a listen server, with the Server and Client traits together.
	 * Off by default because most projects never ship one. With every target off, validation builds once with every trait
	 * offered and the editor world's own answers: NM_Standalone net mode and EditorWorld execution flags, so traits gated on a
	 * Standalone, Server or Client execution flag skip that run, while traits gated on net mode see NM_Standalone.
	 */
	UPROPERTY(EditAnywhere, config, Category = "Entity Config Validation")
	bool bValidateListenServer = false;

	/** Selected targets as execution flags: Standalone, Server, Client, Client | Server. Empty when every target is off. */
	MASSCOMMON_API TArray<EProcessorExecutionFlags, TInlineAllocator<4>> GetEntityConfigValidationTargets() const;
};
