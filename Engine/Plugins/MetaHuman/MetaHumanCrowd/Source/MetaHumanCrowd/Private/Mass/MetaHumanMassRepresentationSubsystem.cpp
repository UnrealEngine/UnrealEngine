// Copyright Epic Games, Inc. All Rights Reserved.

#include "MetaHumanMassRepresentationSubsystem.h"

#include "Engine/World.h"
#include "Engine/SkeletalMesh.h"
#include "MetaHumanCharacterInstance.h"
#include "MetaHumanCrowdPipeline.h"
#include "MetaHumanDefaultPipelineBase.h"
#include "MassRepresentationFragments.h"
#include "MassSkinnedMeshRepresentationTypes.h"
#include "Logging/StructuredLog.h"
#include "Animation/Skeleton.h"
#include "Animation/AnimSequenceTransformProviderData.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(MetaHumanMassRepresentationSubsystem)

DEFINE_LOG_CATEGORY(LogMetaHumanMassRepresentation);

struct FMetaHumanDefaultAssemblyOutput;

FSkinnedMeshInstanceVisualizationDescHandle UMetaHumanMassRepresentationSubsystem::GetSkinnedMeshInstanceByAppearanceId(uint32 AppearanceId) const
{
	check(AppearanceId < static_cast<uint32>(InstanceRegistryData.InstanceRepresentations.Num()));
	return InstanceRegistryData.InstanceRepresentations[AppearanceId].DescHandle;
}

UMetaHumanCharacterInstance* UMetaHumanMassRepresentationSubsystem::GetMetaHumanInstanceByAppearanceId(uint32 AppearanceId) const
{
	check(AppearanceId < static_cast<uint32>(InstanceRegistryData.InstanceRepresentations.Num()));
	check(InstanceRegistryData.InstanceRepresentations[AppearanceId].SourceInstance.IsValid());
	return InstanceRegistryData.InstanceRepresentations[AppearanceId].SourceInstance.Get();
}

TArray<uint32> UMetaHumanMassRepresentationSubsystem::InitializeMetaHumanInstanceRegistry(const TArray<UMetaHumanCharacterInstance*>& InstanceData, UAnimSequenceTransformProviderData* ParentAnimSequence, TArray<TObjectPtr<UMaterialInterface>> HeadMaterialOverrides)
{
	TArray<uint32> UsedIds;
	for (UMetaHumanCharacterInstance* Instance : InstanceData)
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
				auto GetTransformProvider = [&](USkeletalMesh* Mesh) -> UAnimSequenceTransformProviderData*
				{
					UAnimSequenceTransformProviderData* ParentASTPD = AssemblyOutput->BakedAnimRootProvider
						? AssemblyOutput->BakedAnimRootProvider.Get()
						: ParentAnimSequence;

					return GetSequence(Mesh, ParentASTPD);
				};

				TArray<TObjectPtr<USkeletalMesh>> AllMeshes;
				// Build an instance description from the Instance data
				FSkinnedMeshInstanceVisualizationDesc MetaHumanSkinnedMeshInstanceDesc;

				// All mesh parts must always animate regardless of screen size so that multi-part
				// characters stay in sync and motion vectors are set correctly on all parts.
				constexpr float AlwaysAnimate = -1.0f;

				if (AssemblyOutput->FaceMesh)
				{
					FMassSkinnedMeshInstanceVisualizationMeshDesc FaceMeshDescription;
					FaceMeshDescription.bCastShadows = true;
					FaceMeshDescription.AnimationMinScreenSize = AlwaysAnimate;
					FaceMeshDescription.Asset = AssemblyOutput->FaceMesh;
					FaceMeshDescription.TransformProvider = GetTransformProvider(AssemblyOutput->FaceMesh);
					Algo::Transform(HeadMaterialOverrides, FaceMeshDescription.MaterialOverrides, [](TObjectPtr<UMaterialInterface> Obj) { return TWeakObjectPtr<UMaterialInterface>(Obj); });
					MetaHumanSkinnedMeshInstanceDesc.Meshes.Add(FaceMeshDescription);
				}

				if (AssemblyOutput->BodyMesh && AssemblyOutput->bBodyMeshVisible)
				{
					FMassSkinnedMeshInstanceVisualizationMeshDesc BodyMeshDescription;
					BodyMeshDescription.bCastShadows = true;
					BodyMeshDescription.AnimationMinScreenSize = AlwaysAnimate;
					BodyMeshDescription.Asset = AssemblyOutput->BodyMesh;
					BodyMeshDescription.TransformProvider = GetTransformProvider(AssemblyOutput->BodyMesh);
					MetaHumanSkinnedMeshInstanceDesc.Meshes.Add(BodyMeshDescription);
				}

				// Create grooms as ISKM
				for (const FMetaHumanCrowdGroomAssemblyOutput& GroomAssembly : AssemblyOutput->Grooms)
				{
					if (GroomAssembly.CardsMesh)
					{
						FMassSkinnedMeshInstanceVisualizationMeshDesc GroomMeshDescription;
						GroomMeshDescription.bCastShadows = true;
						GroomMeshDescription.AnimationMinScreenSize = AlwaysAnimate;
						GroomMeshDescription.Asset = GroomAssembly.CardsMesh;
						GroomMeshDescription.TransformProvider = GetTransformProvider(GroomAssembly.CardsMesh);
						TArray<TObjectPtr<UMaterialInterface>> GroomMaterials;
						GroomAssembly.OverrideMaterials.GenerateValueArray(GroomMaterials);
						Algo::Transform(GroomMaterials, GroomMeshDescription.MaterialOverrides, [](TObjectPtr<UMaterialInterface> Obj) { return TWeakObjectPtr<UMaterialInterface>(Obj); });
						MetaHumanSkinnedMeshInstanceDesc.Meshes.Add(GroomMeshDescription);
					}
				}

				for (const FMetaHumanCrowdClothingAssemblyOutput& ClothingInfo : AssemblyOutput->Clothing)
				{
					if (ClothingInfo.OutfitMesh)
					{
						FMassSkinnedMeshInstanceVisualizationMeshDesc OutfitPartDescription;
						OutfitPartDescription.bCastShadows = true;
						OutfitPartDescription.AnimationMinScreenSize = AlwaysAnimate;
						OutfitPartDescription.Asset = ClothingInfo.OutfitMesh;
						OutfitPartDescription.TransformProvider = GetTransformProvider(ClothingInfo.OutfitMesh);
						// TODO: this is probably wrong, but gives us something to start with...
						TArray<TObjectPtr<UMaterialInterface>> OutfitMaterials;
						ClothingInfo.OverrideMaterials.GenerateValueArray(OutfitMaterials);
						Algo::Transform(OutfitMaterials, OutfitPartDescription.MaterialOverrides, [](TObjectPtr<UMaterialInterface> Obj) { return TWeakObjectPtr<UMaterialInterface>(Obj); });
						MetaHumanSkinnedMeshInstanceDesc.Meshes.Add(OutfitPartDescription);
					}
				}

				// TODO - passthrough material properties
				//SkinnedMeshInstanceDesc.CustomDataFloats = Instance->GetAssemblyInstanceParameters();
				MetaHumanSkinnedMeshInstanceDesc.TransformOffset = FTransform(FRotator(0, -90, 0));
				MetaHumanSkinnedMeshInstanceDesc.bUseTransformOffset = true;

				FMetaHumanMassInstanceRepresentation InstanceRepresentation;
				InstanceRepresentation.DescHandle = FindOrAddSkinnedMeshVisualizationDesc(MetaHumanSkinnedMeshInstanceDesc);
				InstanceRepresentation.SourceInstance = Instance;

				InstanceRegistryData.InstanceRepresentations.Add(InstanceRepresentation);
				UsedIds.Add(InstanceRegistryData.InstanceRepresentations.Num() - 1);
			}
		}
	}
	return UsedIds;
}

UAnimSequenceTransformProviderData* UMetaHumanMassRepresentationSubsystem::GetSequence(USkeletalMesh* SkelMesh, UAnimSequenceTransformProviderData* BaseSequence)
{
	// TODO: Hash collision risks?
	uint32 Key = HashCombine(PointerHash(SkelMesh), PointerHash(BaseSequence));
	if (TObjectPtr<UAnimSequenceTransformProviderData>* Entry = SequenceRegistryData.AnimSequenceMap.Find(Key))
	{
		return *Entry;
	}

	UAnimSequenceTransformProviderData* SequenceProviderData = NewObject<UAnimSequenceTransformProviderData>();

	// Copy skinned asset and sequences from the base provider
	FObjectPropertyBase* SkinnedAssetProperty = CastField<FObjectPropertyBase>(UAnimSequenceTransformProviderData::StaticClass()->FindPropertyByName(TEXT("SkinnedAsset")));
	check(SkinnedAssetProperty);
	SkinnedAssetProperty->SetObjectPropertyValue_InContainer(SequenceProviderData, SkelMesh);

	FProperty* SequencesProperty = UAnimSequenceTransformProviderData::StaticClass()->FindPropertyByName(TEXT("Sequences"));
	check(SequencesProperty);
	SequencesProperty->CopyCompleteValue_InContainer(SequenceProviderData, BaseSequence);

	FProperty* LayersProperty = UAnimSequenceTransformProviderData::StaticClass()->FindPropertyByName(TEXT("Layers"));
	check(LayersProperty);
	LayersProperty->CopyCompleteValue_InContainer(SequenceProviderData, BaseSequence);

	SequenceRegistryData.AnimSequenceMap.Add(Key, SequenceProviderData);
	return SequenceProviderData;
}
