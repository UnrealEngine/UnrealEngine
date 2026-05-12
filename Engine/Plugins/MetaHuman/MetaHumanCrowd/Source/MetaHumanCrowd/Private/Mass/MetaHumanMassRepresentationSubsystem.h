// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "MassRepresentationSubsystem.h"
#include "MassSkinnedMeshRepresentationTypes.h"
#include "MetaHumanMassRepresentationSubsystem.generated.h"

class UMetaHumanCharacterInstance;

DECLARE_LOG_CATEGORY_EXTERN(LogMetaHumanMassRepresentation, Log, All);

#define UE_API METAHUMANCROWD_API

/**
 * Links a UMetaHumanCharacterInstance to its ISKM visualization description.
 */
USTRUCT()
struct FMetaHumanMassInstanceRepresentation
{
	GENERATED_BODY()

	FSkinnedMeshInstanceVisualizationDescHandle DescHandle;

	TWeakObjectPtr<UMetaHumanCharacterInstance> SourceInstance;
};

/**
 * Registry of all MetaHuman instance-to-representation mappings.
 */
USTRUCT()
struct FMetaHumanMassInstanceRegistryData
{
	GENERATED_BODY()

	TArray<FMetaHumanMassInstanceRepresentation> InstanceRepresentations;
};

/**
 * Subsystem responsible for all visual of metahuman mass agents.
 * Extends the engine MassRepresentationSubsystem (which now has native ISKM support)
 * with MetaHuman-specific functionality: MHI registry, appearance management, etc.
 */
UCLASS(MinimalAPI)
class UMetaHumanMassRepresentationSubsystem : public UMassRepresentationSubsystem
{
	GENERATED_BODY()

public:
	/**
	 *  Get the matching ISKM visualization handle for a given appearance ID.
	 */
	FSkinnedMeshInstanceVisualizationDescHandle GetSkinnedMeshInstanceByAppearanceId(uint32 AppearanceId) const;

	/**
	 *  Get the matching MHI for a given appearance ID.
	 */
	UMetaHumanCharacterInstance* GetMetaHumanInstanceByAppearanceId(uint32 AppearanceId) const;

	TArray<uint32> InitializeMetaHumanInstanceRegistry(const TArray<UMetaHumanCharacterInstance*>& InstanceData, TArray<TObjectPtr<UMaterialInterface>> HeadMaterialOverrides);

protected:
	UPROPERTY(Transient)
	FMetaHumanMassInstanceRegistryData InstanceRegistryData;
};

#undef UE_API
