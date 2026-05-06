// Copyright Epic Games, Inc. All Rights Reserved.

#include "Mass/MetaHumanMassRepresentationSubsystem.h"

#include "Engine/World.h"
#include "Engine/SkeletalMesh.h"
#include "MetaHumanInstance.h"
#include "MetaHumanCrowdPipeline.h"
#include "MetaHumanDefaultPipelineBase.h"
#include "MassRepresentationFragments.h"
#include "MassSkinnedMeshRepresentationTypes.h"
#include "Logging/StructuredLog.h"
#include "Misc/NotNull.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(MetaHumanMassRepresentationSubsystem)

DEFINE_LOG_CATEGORY(LogMetaHumanMassRepresentation);

struct FMetaHumanDefaultAssemblyOutput;

namespace UE::MetaHuman::Private
{
	// Simple helper class that collects the custom data values to be used and checks that all values registered against
	// a particular subsystem are consistent.
	class FCustomDataCollection
	{
	public:
		explicit FCustomDataCollection(TMap<uint32, int32>& ExternalRegistry) :
			Registry(ExternalRegistry)
		{
		}

		void Add(const FMassSkinnedMeshInstanceVisualizationMeshDesc& Desc, const TArray<float>& CustomData)
		{
			const uint32 MeshHash = GetTypeHash(Desc);
			const int32 NumFloats = CustomData.Num();
			TArray<float> ToAdd = CustomData;
			if (const int32* Existing = Registry.Find(MeshHash))
			{
				checkf(*Existing == NumFloats,
					TEXT("Two MHIs share an ISKMC (per-mesh Desc hash 0x%08x) but disagree on per-instance custom-data float count (existing=%d, new=%d). All appearances using the same mesh asset/materials must agree."),
					MeshHash, *Existing, NumFloats);
				if (UNLIKELY(NumFloats != *Existing))
				{
					ToAdd.SetNum(*Existing);
				}
			}
			else
			{
				Registry.Add(MeshHash, NumFloats);
			}
			Data.Add(MoveTemp(ToAdd));
		}

		TArray<TArray<float>> Data;
		TMap<uint32, int32>& Registry;
	};

	// Flattens an InstancedMaterialData TMap (keyed by material slot name) into the positional
	// MaterialOverrides array consumed by the MassRepresentation visualization pipeline.
	//
	// If InBaselineOverrides is non-empty it is used as the starting layer (positional, indexed
	// by slot). The TMap entries are then written on top, so per-instance overrides take
	// precedence on the slots they cover while the baseline survives on slots the instance map
	// doesn't touch.
	void BuildMaterialOverridesArray(
		TNotNull<const USkinnedAsset*> Asset,
		const TMap<FName, TObjectPtr<UMaterialInterface>>& InInstancedMaterialData,
		TArray<TWeakObjectPtr<UMaterialInterface>>& OutMaterialOverrides,
		TConstArrayView<TObjectPtr<UMaterialInterface>> InBaselineOverrides = {})
	{
		const TArray<FSkeletalMaterial>& AssetMaterials = Asset->GetMaterials();
		OutMaterialOverrides.Reset();
		OutMaterialOverrides.Reserve(AssetMaterials.Num());
		for (const TObjectPtr<UMaterialInterface>& Baseline : InBaselineOverrides)
		{
			OutMaterialOverrides.Emplace(Baseline);
		}
		OutMaterialOverrides.SetNum(AssetMaterials.Num());

		for (const TPair<FName, TObjectPtr<UMaterialInterface>>& MatDataPair : InInstancedMaterialData)
		{
			const int32 SlotIndex = AssetMaterials.IndexOfByPredicate(
				[SlotName = MatDataPair.Key](const FSkeletalMaterial& Material)
				{
					return Material.MaterialSlotName == SlotName;
				});

			if (SlotIndex == INDEX_NONE)
			{
				// Slot was authored on the source pipeline but isn't present on this fitted
				// mesh, e.g. fitted variants that carry only a subset of the source's slots.
				// Skip rather than misindex.
				UE_LOGFMT(LogMetaHumanMassRepresentation, Verbose,
					"BuildMaterialOverridesArray: slot '{Slot}' not found on asset '{Asset}'; skipping override.",
					MatDataPair.Key, Asset->GetName());
				continue;
			}

			OutMaterialOverrides[SlotIndex] = MatDataPair.Value;
		}
	}
}

FSkinnedMeshInstanceVisualizationDescHandle UMetaHumanMassRepresentationSubsystem::GetSkinnedMeshInstanceByAppearanceId(uint32 AppearanceId) const
{
	check(AppearanceId < static_cast<uint32>(InstanceRegistryData.InstanceRepresentations.Num()));
	return InstanceRegistryData.InstanceRepresentations[AppearanceId].DescHandle;
}

UMetaHumanInstance* UMetaHumanMassRepresentationSubsystem::GetMetaHumanInstanceByAppearanceId(uint32 AppearanceId) const
{
	check(AppearanceId < static_cast<uint32>(InstanceRegistryData.InstanceRepresentations.Num()));
	check(InstanceRegistryData.InstanceRepresentations[AppearanceId].SourceInstance.IsValid());
	return InstanceRegistryData.InstanceRepresentations[AppearanceId].SourceInstance.Get();
}

const TArray<TArray<float>>& UMetaHumanMassRepresentationSubsystem::GetCustomDataFloatsPerMesh(uint32 AppearanceId) const
{
	check(AppearanceId < static_cast<uint32>(InstanceRegistryData.InstanceRepresentations.Num()));
	return InstanceRegistryData.InstanceRepresentations[AppearanceId].CustomDataFloatsPerMesh;
}

#if !UE_BUILD_SHIPPING
TConstArrayView<FName> UMetaHumanMassRepresentationSubsystem::GetMeshRolesForDesc(FSkinnedMeshInstanceVisualizationDescHandle Handle) const
{
	if (!Handle.IsValid())
	{
		return {};
	}
	if (const TArray<FName>* Found = PerDescMeshRoles.Find(Handle.ToIndex()))
	{
		return *Found;
	}
	return {};
}

#endif // !UE_BUILD_SHIPPING

TArray<uint32> UMetaHumanMassRepresentationSubsystem::InitializeMetaHumanInstanceRegistry(const TArray<UMetaHumanInstance*>& InstanceData, TArray<TObjectPtr<UMaterialInterface>> HeadMaterialOverrides)
{
	TArray<uint32> UsedIds;
	for (UMetaHumanInstance* Instance : InstanceData)
	{
		if (!IsValid(Instance))
		{
			UE_LOGFMT(LogMetaHumanMassRepresentation, Error, "Invalid MHI in InstanceData array");
			continue;
		}

		Instance->Assemble();

		if (!Instance->GetAssemblyOutput().IsValid())
		{
			UE_LOGFMT(LogMetaHumanMassRepresentation, Error, "No MHI Assembly output available");
			continue;
		}

		// Check have we already added this MHI. Todo - use some kind of map maybe?
		bool bFound = false;
		for (int32 Index = 0; Index < InstanceRegistryData.InstanceRepresentations.Num(); Index++)
		{
			if (InstanceRegistryData.InstanceRepresentations[Index].SourceInstance == Instance)
			{
				UsedIds.Add(Index);
				bFound = true;
				break;
			}
		}

		if (!bFound)
		{
			if (const FMetaHumanCrowdAssemblyOutput* AssemblyOutput = Instance->GetAssemblyOutput().GetPtr<FMetaHumanCrowdAssemblyOutput>())
			{
				// Build an instance description from the Instance data
				FSkinnedMeshInstanceVisualizationDesc MetaHumanSkinnedMeshInstanceDesc;

				// All mesh parts must always animate regardless of screen size so that multi-part
				// characters stay in sync and motion vectors are set correctly on all parts.
				constexpr float AlwaysAnimate = -1.0f;

				UE::MetaHuman::Private::FCustomDataCollection CustomData(NumCustomDataFloatsByMeshHash);

#if !UE_BUILD_SHIPPING
				TArray<FName> PerMeshRoles;
#endif // !UE_BUILD_SHIPPING

				if (AssemblyOutput->InstancedFaceMesh)
				{
					FMassSkinnedMeshInstanceVisualizationMeshDesc FaceMeshDescription;
					FaceMeshDescription.bCastShadows = true;
					FaceMeshDescription.AnimationMinScreenSize = AlwaysAnimate;
					FaceMeshDescription.Asset = AssemblyOutput->InstancedFaceMesh;
					FaceMeshDescription.TransformProvider = AssemblyOutput->InstancedFaceMeshTransformProvider;
					UE::MetaHuman::Private::BuildMaterialOverridesArray(
						AssemblyOutput->InstancedFaceMesh,
						AssemblyOutput->InstancedFaceMaterialOverrides,
						FaceMeshDescription.MaterialOverrides,
						HeadMaterialOverrides);

					MetaHumanSkinnedMeshInstanceDesc.Meshes.Add(FaceMeshDescription);
					CustomData.Add(FaceMeshDescription, {});
#if !UE_BUILD_SHIPPING
					PerMeshRoles.Add(UE::MetaHuman::Crowd::ISKMRole::Face);
#endif // !UE_BUILD_SHIPPING
				}

				if (AssemblyOutput->bIsBodyMeshVisible && AssemblyOutput->InstancedBodyMesh)
				{
					FMassSkinnedMeshInstanceVisualizationMeshDesc BodyMeshDescription;
					BodyMeshDescription.bCastShadows = true;
					BodyMeshDescription.AnimationMinScreenSize = AlwaysAnimate;
					BodyMeshDescription.Asset = AssemblyOutput->InstancedBodyMesh;
					BodyMeshDescription.TransformProvider = AssemblyOutput->InstancedBodyMeshTransformProvider;
					MetaHumanSkinnedMeshInstanceDesc.Meshes.Add(BodyMeshDescription);
					CustomData.Add(BodyMeshDescription, {});
#if !UE_BUILD_SHIPPING
					PerMeshRoles.Add(UE::MetaHuman::Crowd::ISKMRole::Body);
#endif // !UE_BUILD_SHIPPING
				}

				// Create grooms as ISKM
				for (const FMetaHumanCrowdInstancedGroomAssemblyOutput& GroomAssembly : AssemblyOutput->InstancedGrooms)
				{
					if (GroomAssembly.CardsMesh)
					{
						FMassSkinnedMeshInstanceVisualizationMeshDesc GroomMeshDescription;
						GroomMeshDescription.bCastShadows = true;
						GroomMeshDescription.AnimationMinScreenSize = AlwaysAnimate;
						GroomMeshDescription.Asset = GroomAssembly.CardsMesh;
						GroomMeshDescription.TransformProvider = GroomAssembly.TransformProvider;
						UE::MetaHuman::Private::BuildMaterialOverridesArray(
							GroomAssembly.CardsMesh,
							GroomAssembly.InstancedMaterialData,
							GroomMeshDescription.MaterialOverrides);
						MetaHumanSkinnedMeshInstanceDesc.Meshes.Add(GroomMeshDescription);
						CustomData.Add(GroomMeshDescription, GroomAssembly.InstancedMeshCustomDataFloats);
#if !UE_BUILD_SHIPPING
						PerMeshRoles.Add(UE::MetaHuman::Crowd::ISKMRole::Groom);
#endif // !UE_BUILD_SHIPPING
					}
				}

				for (const FMetaHumanCrowdInstancedClothingAssemblyOutput& ClothingInfo : AssemblyOutput->InstancedClothing)
				{
					if (ClothingInfo.OutfitMesh)
					{
						FMassSkinnedMeshInstanceVisualizationMeshDesc OutfitPartDescription;
						OutfitPartDescription.bCastShadows = true;
						OutfitPartDescription.AnimationMinScreenSize = AlwaysAnimate;
						OutfitPartDescription.Asset = ClothingInfo.OutfitMesh;
						OutfitPartDescription.TransformProvider = ClothingInfo.TransformProvider;
						UE::MetaHuman::Private::BuildMaterialOverridesArray(
							ClothingInfo.OutfitMesh,
							ClothingInfo.InstancedMaterialData,
							OutfitPartDescription.MaterialOverrides);
						MetaHumanSkinnedMeshInstanceDesc.Meshes.Add(OutfitPartDescription);
						CustomData.Add(OutfitPartDescription, ClothingInfo.InstancedMeshCustomDataFloats);
#if !UE_BUILD_SHIPPING
						PerMeshRoles.Add(UE::MetaHuman::Crowd::ISKMRole::Outfit);
#endif // !UE_BUILD_SHIPPING
					}
				}

				MetaHumanSkinnedMeshInstanceDesc.TransformOffset = FTransform(FRotator(0, -90, 0));
				MetaHumanSkinnedMeshInstanceDesc.bUseTransformOffset = true;

				FMetaHumanMassInstanceRepresentation InstanceRepresentation;
				InstanceRepresentation.DescHandle = FindOrAddSkinnedMeshVisualizationDesc(MetaHumanSkinnedMeshInstanceDesc);
				InstanceRepresentation.SourceInstance = Instance;
				InstanceRepresentation.CustomDataFloatsPerMesh = MoveTemp(CustomData.Data);

#if !UE_BUILD_SHIPPING
				PerDescMeshRoles.FindOrAdd(InstanceRepresentation.DescHandle.ToIndex()) = MoveTemp(PerMeshRoles);
#endif // !UE_BUILD_SHIPPING

				InstanceRegistryData.InstanceRepresentations.Add(InstanceRepresentation);
				UsedIds.Add(InstanceRegistryData.InstanceRepresentations.Num() - 1);
			}
		}
	}
	return UsedIds;
}
