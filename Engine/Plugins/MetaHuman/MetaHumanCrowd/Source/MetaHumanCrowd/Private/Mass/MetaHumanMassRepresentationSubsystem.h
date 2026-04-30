// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "MassRepresentationSubsystem.h"
#include "MassSkinnedMeshRepresentationTypes.h"
#include "Misc/Build.h"

#include "MetaHumanMassRepresentationSubsystem.generated.h"

class UMetaHumanCharacterInstance;

DECLARE_LOG_CATEGORY_EXTERN(LogMetaHumanMassRepresentation, Log, All);

#define UE_API METAHUMANCROWD_API

#if !UE_BUILD_SHIPPING
// Role tags consumed by the mh.Crowd.DebugISKMs overlay; string form is stable for external tooling.
namespace UE::MetaHuman::Crowd::ISKMRole
{
	inline const FName Face   = TEXT("Face");
	inline const FName Body   = TEXT("Body");
	inline const FName Groom  = TEXT("Groom");
	inline const FName Outfit = TEXT("Outfit");
}
#endif // !UE_BUILD_SHIPPING


/** Links a UMetaHumanCharacterInstance to its ISKM visualization description. */
USTRUCT()
struct FMetaHumanMassInstanceRepresentation
{
	GENERATED_BODY()

	FSkinnedMeshInstanceVisualizationDescHandle DescHandle;

	TWeakObjectPtr<UMetaHumanCharacterInstance> SourceInstance;

	/** Per-instance custom-data float slices for this appearance, indexed in Desc.Meshes order. */
	TArray<TArray<float>> CustomDataFloatsPerMesh;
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

	/** Per-mesh custom-data slices for the appearance, indexed in Desc.Meshes order. */
	const TArray<TArray<float>>& GetCustomDataFloatsPerMesh(uint32 AppearanceId) const;

#if !UE_BUILD_SHIPPING
	/** Role tag (Face / Body / Groom / Outfit) per Desc.Meshes entry; empty view for unknown handles. */
	TConstArrayView<FName> GetMeshRolesForDesc(FSkinnedMeshInstanceVisualizationDescHandle Handle) const;
#endif // !UE_BUILD_SHIPPING

protected:
	UPROPERTY(Transient)
	FMetaHumanMassInstanceRegistryData InstanceRegistryData;

	/** Per-mesh-Desc-hash -> per-instance custom-data float count. Source of truth for the registry-time consistency assertion. */
	TMap<uint32, int32> NumCustomDataFloatsByMeshHash;

#if !UE_BUILD_SHIPPING
	// Keyed by DescHandle.ToIndex() because FSkinnedMeshInstanceVisualizationDescHandle has no GetTypeHash.
	TMap<int32, TArray<FName>> PerDescMeshRoles;
#endif // !UE_BUILD_SHIPPING
};

#undef UE_API
