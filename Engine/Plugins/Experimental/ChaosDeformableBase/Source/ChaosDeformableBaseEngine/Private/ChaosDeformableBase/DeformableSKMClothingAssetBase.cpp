// Copyright Epic Games, Inc. All Rights Reserved.

#include "ChaosDeformableBase/DeformableSKMClothingAssetBase.h"
#include "ChaosDeformableBase/DeformableAssetBase.h"

#if WITH_EDITOR
#include "Components/SkeletalMeshComponent.h"
#include "Engine/SkinnedAssetAsyncCompileUtils.h"
#include "Rendering/SkeletalMeshModel.h"
#include "Rendering/SkeletalMeshRenderData.h"
#include "ClothingAsset.h"
#include "Framework/Notifications/NotificationManager.h"
#include "Widgets/Notifications/SNotificationList.h"
#endif  // #if WITH_EDITOR

#include UE_INLINE_GENERATED_CPP_BY_NAME(DeformableSKMClothingAssetBase)

DEFINE_LOG_CATEGORY_STATIC(LogChaosDeformableSKMClothing, Log, All);

#define LOCTEXT_NAMESPACE "DeformableSKMClothingAssetBase"

namespace UE::Chaos::Deformable::Private
{
	static FString MakeSimulationModelIdString(const FName Name, const FGuid Guid)
	{
		return FString::Format(TEXT("{0}-{1}"), { Name.ToString(), Guid.ToString() });
	}

#if WITH_EDITOR
	// Modified version of FLODUtilities::UnbindClothingAndBackup to only unbind specified assets
	static void UnbindClothingAndBackup(USkeletalMesh& SkeletalMesh, const UDeformableSKMClothingAssetBase& ClothingAsset, TArray<ClothingAssetUtils::FClothingAssetMeshBinding>& ClothingBindings)
	{
		ClothingBindings.Reset();

		if (SkeletalMesh.GetImportedModel())
		{
			auto UnbindClothingLODAndBackup = [&SkeletalMesh, &ClothingAsset](const int32 LODIndex, TArray<ClothingAssetUtils::FClothingAssetMeshBinding>& ClothingLODBindings)
				{
					ClothingLODBindings.Reset();

					TIndirectArray<FSkeletalMeshLODModel>& LODModels = SkeletalMesh.GetImportedModel()->LODModels;
					if (LODModels.IsValidIndex(LODIndex))
					{
						FSkeletalMeshLODModel& LODModel = LODModels[LODIndex];

						// Store this LOD's bindings
						ClothingAssetUtils::GetAllLodMeshClothingAssetBindings(&SkeletalMesh, ClothingLODBindings, LODIndex);

						// Unbind this model's LOD
						for (ClothingAssetUtils::FClothingAssetMeshBinding& Binding : ClothingLODBindings)
						{
							if (Binding.LODIndex == LODIndex && Binding.Asset == &ClothingAsset)
							{
								const int32 OriginalDataSectionIndex = LODModel.Sections[Binding.SectionIndex].OriginalDataSectionIndex;
								Binding.Asset->UnbindFromSkeletalMesh(&SkeletalMesh, Binding.LODIndex, Binding.SectionIndex);
								Binding.SectionIndex = OriginalDataSectionIndex;

								FSkelMeshSourceSectionUserData& SectionUserData = LODModel.UserSectionsData.FindChecked(OriginalDataSectionIndex);
								SectionUserData.ClothingData.AssetGuid = FGuid();
								SectionUserData.ClothingData.AssetLodIndex = INDEX_NONE;
								SectionUserData.CorrespondClothAssetIndex = INDEX_NONE;
							}
						}
					}
				};

			for (int32 LODIndex = 0; LODIndex < SkeletalMesh.GetImportedModel()->LODModels.Num(); ++LODIndex)
			{
				TArray<ClothingAssetUtils::FClothingAssetMeshBinding> ClothingLODBindings;
				UnbindClothingLODAndBackup(LODIndex, ClothingLODBindings);
				ClothingBindings.Append(ClothingLODBindings);
			}
		}
	}

	// Modified version of FLODUtilities::RestoreClothingFromBackup to only rebind specified assets
	static void RestoreClothingFromBackup(USkeletalMesh& SkeletalMesh, const UDeformableSKMClothingAssetBase& ClothingAsset, TArray<ClothingAssetUtils::FClothingAssetMeshBinding>& ClothingBindings)
	{
		if (SkeletalMesh.GetImportedModel() && ClothingAsset.GetSimulationModelIndex() != INDEX_NONE)
		{
			auto RestoreClothingLODFromBackup = [&SkeletalMesh, &ClothingAsset](const int32 LODIndex, TArray<ClothingAssetUtils::FClothingAssetMeshBinding>& ClothingBindings)
				{
					TIndirectArray<FSkeletalMeshLODModel>& LODModels = SkeletalMesh.GetImportedModel()->LODModels;
					if (LODModels.IsValidIndex(LODIndex))
					{
						FSkeletalMeshLODModel& LODModel = SkeletalMesh.GetImportedModel()->LODModels[LODIndex];
						for (ClothingAssetUtils::FClothingAssetMeshBinding& Binding : ClothingBindings)
						{
							if (Binding.LODIndex == LODIndex && Binding.Asset == &ClothingAsset)
							{
								for (int32 SectionIndex = 0; SectionIndex < LODModel.Sections.Num(); ++SectionIndex)
								{
									if (LODModel.Sections[SectionIndex].OriginalDataSectionIndex == Binding.SectionIndex)
									{
										if (Binding.Asset->BindToSkeletalMesh(&SkeletalMesh, Binding.LODIndex, SectionIndex, Binding.AssetInternalLodIndex))
										{
											// If successful set back the section user data
											FSkelMeshSourceSectionUserData& SectionUserData = LODModel.UserSectionsData.FindChecked(Binding.SectionIndex);
											SectionUserData.CorrespondClothAssetIndex = LODModel.Sections[SectionIndex].CorrespondClothAssetIndex;
											SectionUserData.ClothingData = LODModel.Sections[SectionIndex].ClothingData;
										}
										break;  // Found the section, next binding
									}
								}
							}
						}
					}
				};

			for (int32 LODIndex = 0; LODIndex < SkeletalMesh.GetImportedModel()->LODModels.Num(); ++LODIndex)
			{
				RestoreClothingLODFromBackup(LODIndex, ClothingBindings);
			}
		}
	}
#endif
}

UDeformableSKMClothingAssetBase::UDeformableSKMClothingAssetBase(const FObjectInitializer& ObjectInitializer)
	: Super(ObjectInitializer)
{
	if (!IsTemplate())
	{
		UClothingAssetBase::AssetGuid = FGuid::NewGuid();
	}
}

bool UDeformableSKMClothingAssetBase::HasAnySimulationMeshData(const int32 LODIndex) const
{
	return ModelHasBindableData(SimulationModelIndex, LODIndex);
}

TArray<FString> UDeformableSKMClothingAssetBase::GetSimulationModelIds() const
{
	using namespace UE::Chaos::Deformable::Private;

	TArray<FString> SimulationModelIds;
	const int32 NumSimulationModels = GetNumSimulationModels();
	SimulationModelIds.Reserve(NumSimulationModels);
	for (int32 ModelIndex = 0; ModelIndex < NumSimulationModels; ++ModelIndex)
	{
		if (ModelHasBindableData(ModelIndex, INDEX_NONE))
		{
			SimulationModelIds.Emplace(MakeSimulationModelIdString(
				GetSimulationModelNameForIndex(ModelIndex),
				GetSimulationModelGuidForIndex(ModelIndex)));
		}
	}
	return SimulationModelIds;
}

void UDeformableSKMClothingAssetBase::RefreshBoneMapping(USkeletalMesh* SkeletalMesh)
{
	TRACE_CPUPROFILER_EVENT_SCOPE(UDeformableSKMClothingAssetBase::RefreshBoneMapping);

	// Remove the transient simulation model. It is always recreated if a bone remap is needed.
	ResetTransientSimulationModel();

	if (!SkeletalMesh || !GetAssetBase() || !IsValid())
	{
		return;
	}

	RebuildTransientSimulationModel(*SkeletalMesh);
}

#if WITH_EDITOR
void UDeformableSKMClothingAssetBase::OnAssetChanged(const bool bReregisterComponents)
{
	// If the asset has changed, check whether the current specified model still exists in this new asset, otherwise update the model guid
	const FGuid SimulationModelGuid = GetSimulationModelGuid();
	FGuid ModelGuid;
	int32 ModelIndex = INDEX_NONE;

	if (GetAssetBase())
	{
		if (const int32 NumSimulationModels = GetNumSimulationModels())
		{
			// Find a matching model GUID
			for (ModelIndex = 0; ModelIndex < NumSimulationModels; ++ModelIndex)
			{
				if (GetSimulationModelGuidForIndex(ModelIndex) == SimulationModelGuid)
				{
					break;
				}
			}

			if (ModelIndex == NumSimulationModels)
			{
				// Try locate a model with a similar name to update to a valid GUID if possible
				const FName SimulationModelName = GetSimulationModelName();

				for (ModelIndex = 0; ModelIndex < NumSimulationModels; ++ModelIndex)
				{
					if (GetSimulationModelNameForIndex(ModelIndex) == SimulationModelName)
					{
						break;
					}
				}

				if (ModelIndex == NumSimulationModels)
				{
					// Or reset to the first model if there isn't one
					ModelIndex = 0;
				}
			}

			ModelGuid = GetSimulationModelGuidForIndex(ModelIndex);
		}
	}

	// Notify the model has changed
	if (SimulationModelIndex != ModelIndex || SimulationModelGuid != ModelGuid)
	{
		SimulationModelIndex = ModelIndex;

		OnModelChanged();
	}

	if (const USkeletalMesh* const OwnerMesh = Cast<USkeletalMesh>(GetOuter()))
	{
		if (bReregisterComponents)
		{
			for (TObjectIterator<USkeletalMeshComponent> It; It; ++It)
			{
				if (USkeletalMeshComponent* const Component = *It)
				{
					if (Component->GetSkeletalMeshAsset() == OwnerMesh)
					{
						FComponentReregisterContext Context(Component);
						// Context goes out of scope, causing Component to be re-registered
					}
				}
			}
		}

		// Warn asset model already in use
		for (const UClothingAssetBase* const& MeshClothingAsset : OwnerMesh->GetMeshClothingAssets())
		{
			if (const UDeformableSKMClothingAssetBase* const Other = Cast<const UDeformableSKMClothingAssetBase>(MeshClothingAsset))
			{
				if (Other != this &&
					Other->GetAssetBase() == GetAssetBase() &&
					Other->SimulationModelIndex == SimulationModelIndex)
				{
					FNotificationInfo NotificationInfo(LOCTEXT("WarningUsingDuplicateAssetModel",
						"This asset and simulation model is already set to another Clothing Data.\n"
						"For performance reason, prefer binding a single Clothing Data to multiple LOD sections instead."));
					NotificationInfo.ExpireDuration = 10.f;
					FSlateNotificationManager::Get().AddNotification(NotificationInfo);
					UE_LOG(LogChaosDeformableSKMClothing, Warning, TEXT("%s"), *NotificationInfo.Text.Get().ToString());
					break;
				}
			}
		}
	}
}

void UDeformableSKMClothingAssetBase::PostLoad()
{
	Super::PostLoad();

	// Subscribe to PostMeshCached to keep the stored model id in sync when the Skeletal Mesh reloads or rebuilds
	if (USkeletalMesh* const SkeletalMesh = Cast<USkeletalMesh>(GetOuter()))
	{
		SkeletalMesh->OnPostMeshCached().AddUObject(this, &UDeformableSKMClothingAssetBase::OnPostMeshCached);
	}
}

void UDeformableSKMClothingAssetBase::BeginDestroy()
{
	Super::BeginDestroy();

	if (USkeletalMesh* const SkeletalMesh = Cast<USkeletalMesh>(GetOuter()))
	{
		SkeletalMesh->OnPostMeshCached().RemoveAll(this);
	}
}

void UDeformableSKMClothingAssetBase::OnPostMeshCached(USkeletalMesh* /*SkeletalMesh*/)
{
	// The mesh derived data was just cached against the live model guid, so re-sync the stored id here.
	// Assign directly, no OnModelChanged (would re-enter the build) and no Modify (the id re-derives every load).
	using namespace UE::Chaos::Deformable::Private;
	if (SimulationModelIndex >= 0 && SimulationModelIndex < GetNumSimulationModels())
	{
		SimulationModelId = MakeSimulationModelIdString(
			GetSimulationModelNameForIndex(SimulationModelIndex),
			GetSimulationModelGuidForIndex(SimulationModelIndex));
	}
}

void UDeformableSKMClothingAssetBase::PostEditChangeProperty(FPropertyChangedEvent& PropertyChangedEvent)
{
	Super::PostEditChangeProperty(PropertyChangedEvent);

	if (PropertyChangedEvent.GetPropertyName() == GET_MEMBER_NAME_CHECKED(UDeformableSKMClothingAssetBase, SimulationModelId))
	{
		// Resolve the new model index first, otherwise OnModelChanged rewrites the Id from the stale index and the dropdown selection reverts
		ResolveModelIndexFromId();
		OnModelChanged();
	}
}

void UDeformableSKMClothingAssetBase::ResolveModelIndexFromId()
{
	SimulationModelIndex = INDEX_NONE;
	if (!GetAssetBase())
	{
		return;
	}
	const FGuid ModelGuid = GetSimulationModelGuid();
	for (int32 ModelIndex = 0; ModelIndex < GetNumSimulationModels(); ++ModelIndex)
	{
		if (GetSimulationModelGuidForIndex(ModelIndex) == ModelGuid)
		{
			SimulationModelIndex = ModelIndex;
			return;
		}
	}
	// Fallback to a name match when the GUID isn't found
	const FName ModelName = GetSimulationModelName();
	for (int32 ModelIndex = 0; ModelIndex < GetNumSimulationModels(); ++ModelIndex)
	{
		if (GetSimulationModelNameForIndex(ModelIndex) == ModelName)
		{
			SimulationModelIndex = ModelIndex;
			return;
		}
	}
}

void UDeformableSKMClothingAssetBase::OnModelChanged()
{
	// Update the SimulationModelId dropdown property
	using namespace UE::Chaos::Deformable::Private;
	SimulationModelId = (SimulationModelIndex != INDEX_NONE) ?
		MakeSimulationModelIdString(GetSimulationModelNameForIndex(SimulationModelIndex), GetSimulationModelGuidForIndex(SimulationModelIndex)) :
		FString();

	// Unbind/rebind clothing with the new GUID
	if (USkeletalMesh* const SkeletalMesh = Cast<USkeletalMesh>(GetOuter()))
	{
		FScopedSkeletalMeshPostEditChange ScopedPostEditChange(SkeletalMesh);  // Prevent the skeletal mesh from rebuilding until the unbind/rebind operation is complete

		TArray<ClothingAssetUtils::FClothingAssetMeshBinding> ClothingBindings;
		UE::Chaos::Deformable::Private::UnbindClothingAndBackup(*SkeletalMesh, *this, ClothingBindings);
		UE::Chaos::Deformable::Private::RestoreClothingFromBackup(*SkeletalMesh, *this, ClothingBindings);
		SkeletalMesh->InvalidateDeriveDataCacheGUID();  // Force the render data to rebuild
	}

	// Invalidate the transient simulation model.
	ResetTransientSimulationModel();
}

FGuid UDeformableSKMClothingAssetBase::GetSimulationModelGuid() const
{
	int32 DashIndex;
	return SimulationModelId.FindLastChar(TEXT('-'), DashIndex) ?
		FGuid(SimulationModelId.RightChop(DashIndex + 1)) : FGuid();
}

FName UDeformableSKMClothingAssetBase::GetSimulationModelName() const
{
	int32 DashIndex;
	return SimulationModelId.FindLastChar(TEXT('-'), DashIndex) ?
		FName(SimulationModelId.LeftChop(SimulationModelId.Len() - DashIndex)) : FName();
}

bool UDeformableSKMClothingAssetBase::BindToSkeletalMesh(USkeletalMesh* SkeletalMesh, const int32 MeshLodIndex, const int32 SectionIndex, const int32 AssetLodIndex)
{
	if (!ensure(SkeletalMesh) ||
		!ensure(SkeletalMesh == GetOuter()) ||
		!ensure(SkeletalMesh->GetImportedModel()) ||
		!ensure(SkeletalMesh->GetImportedModel()->LODModels.IsValidIndex(MeshLodIndex)) ||
		!ensure(SkeletalMesh->GetImportedModel()->LODModels[MeshLodIndex].Sections.IsValidIndex(SectionIndex)) ||
		!ensure(MeshLodIndex == AssetLodIndex))
	{
		return false;
	}

	// A bind from within this mesh's own build only logs its issues, since notifying on every rebuild would be noise.
	// It also skips cache invalidation, since the rebuilt data is about to be cached under the current key.
	const bool bIsInsideThisMeshBuild = !FSkinnedAssetAsyncBuildScope::ShouldWaitOnLockedProperties(SkeletalMesh);
	auto ReportBindingIssue = [this, bIsInsideThisMeshBuild](const FText& Text)
		{
			if (bIsInsideThisMeshBuild)
			{
				UE_LOG(LogChaosDeformableSKMClothing, Warning, TEXT("%s"), *Text.ToString());
			}
			else
			{
				WarningNotification(Text);
			}
		};

	// When FScopedSkeletalMeshPostEditChange goes out of scope it causes the postedit change and components to be re-registered and the mesh to rebuild
	FScopedSkeletalMeshPostEditChange SkeletalMeshPostEditChange(SkeletalMesh);

	// Get the original render section
	FSkeletalMeshLODModel& SkeletalMeshLODModel = SkeletalMesh->GetImportedModel()->LODModels[MeshLodIndex];
	FSkelMeshSection& SkelMeshSection = SkeletalMeshLODModel.Sections[SectionIndex];

	// Detect a partial binding state
	// The GUID is already set but no mapping data was ever generated (e.g. if the asset was null on the first bind).
	// Assigning the same GUID will not change the DDC key, so an explicit invalidation is done at the end unless the bind is part of a build.
	const bool bWasPartiallyBound = (SkelMeshSection.ClothingData.AssetGuid == AssetGuid) && !SkelMeshSection.HasClothingData();

	// Clear the proxy deformer mappings data now in case the simulation model is invalid
	SkelMeshSection.ClothMappingDataLODs.Reset();

	// Set the asset guid
	SkelMeshSection.ClothingData.AssetGuid = AssetGuid;
	SkelMeshSection.ClothingData.AssetLodIndex = AssetLodIndex;

	// Set the asset index, used during rendering to pick the correct sim mesh buffer
	int32 AssetIndex = INDEX_NONE;
	verify(SkeletalMesh->GetMeshClothingAssets().Find(this, AssetIndex));
	SkelMeshSection.CorrespondClothAssetIndex = (int16)AssetIndex;

	// Retrieve the simulation model
	if (!GetAssetBase())
	{
		const FText Text = FText::Format(
			LOCTEXT("NoAssetHasBeenSet", "Clothing Data [{0}]: no Asset has been set."),
			FText::FromString(GetName()));
		ReportBindingIssue(Text);
		return true;  // Must return true, this is to avoid breaking the binding when the simulation model is invalid
	}
	if (SimulationModelIndex == INDEX_NONE)
	{
		const FText Text = FText::Format(
			LOCTEXT("NotASimulationModelOfAsset", "Clothing Data [{0}]: [{1}] is not an existing Simulation Model of Asset [{2}]."),
			FText::FromString(GetName()),
			FText::FromName(GetSimulationModelName()),
			FText::FromName(GetAssetBase()->GetFName()));
		ReportBindingIssue(Text);
		return true;  // Must return true, this is to avoid breaking the binding when the simulation model is invalid
	}
	if (!ModelHasBindableData(SimulationModelIndex, AssetLodIndex))
	{
		const FText Text = FText::Format(
			LOCTEXT("EmptySimulationModel", "Clothing Data [{0}]: [{1}] is an empty Simulation Model of Asset [{2}] at LOD{3}."),
			FText::FromString(GetName()),
			FText::FromName(GetSimulationModelName()),
			FText::FromName(GetAssetBase()->GetFName()),
			AssetLodIndex);
		ReportBindingIssue(Text);
		return true;  // Must return true, this is to avoid breaking the binding when the simulation model is invalid
	}

	// Set the new section bone map, adding the simulation model bones
	TArray<FBoneIndexType> BoneMap = SkelMeshSection.BoneMap;
	for (const FName BoneName : GetModelUsedBoneNames(SimulationModelIndex))
	{
		const int32 BoneIndex = SkeletalMesh->GetRefSkeleton().FindBoneIndex(BoneName);
		if (BoneIndex != INDEX_NONE)
		{
			BoneMap.AddUnique(BoneIndex);
		}
	}

	SkelMeshSection.BoneMap = MoveTemp(BoneMap);

	bool bRequireBoneChange = false;
	for (FBoneIndexType& BoneIndex : SkelMeshSection.BoneMap)
	{
		if (!SkeletalMeshLODModel.RequiredBones.Contains(BoneIndex))
		{
			bRequireBoneChange = true;
			if (SkeletalMesh->GetRefSkeleton().IsValidIndex(BoneIndex))
			{
				SkeletalMeshLODModel.RequiredBones.Add(BoneIndex);
				SkeletalMeshLODModel.ActiveBoneIndices.AddUnique(BoneIndex);
			}
		}
	}
	if (bRequireBoneChange)
	{
		SkeletalMeshLODModel.RequiredBones.Sort();
		SkeletalMesh->GetRefSkeleton().EnsureParentsExistAndSort(SkeletalMeshLODModel.ActiveBoneIndices);
	}

	// Set the deformer mappings, first looking for a suitable asset render section to copy the mapping from
	int32 MatchingDeformerSectionIndex = INDEX_NONE;
	if (const FSkeletalMeshRenderData* const AssetRenderData = GetAssetBase()->GetResourceForRendering())
	{
		if (AssetRenderData->LODRenderData.IsValidIndex(AssetLodIndex))
		{
			const FSkeletalMeshLODRenderData& AssetLODRenderData = AssetRenderData->LODRenderData[AssetLodIndex];
			const FPositionVertexBuffer& AssetPositionVertexBuffer = AssetLODRenderData.StaticVertexBuffers.PositionVertexBuffer;

			TArray<FSoftSkinVertex> SkelMeshVertices;
			SkeletalMeshLODModel.GetVertices(SkelMeshVertices);
			const int32 SkelMeshVertexOffset = SkelMeshSection.BaseVertexIndex;

			for (int32 DeformerSectionIndex = 0; DeformerSectionIndex < AssetLODRenderData.RenderSections.Num(); ++DeformerSectionIndex)
			{
				const FSkelMeshRenderSection& AssetRenderSection = AssetLODRenderData.RenderSections[DeformerSectionIndex];
				if (AssetRenderSection.CorrespondClothAssetIndex == SimulationModelIndex &&  // The asset's own sections are keyed by model index
					AssetRenderSection.HasClothingData() &&  // The section must have mapping to copy from
					AssetRenderSection.GetNumVertices() == SkelMeshSection.GetNumVertices())
				{
					const int32 AssetVertexOffset = AssetRenderSection.BaseVertexIndex;

					bool bVertexPositionsMatch = true;
					for (int32 VertexIndex = 0; VertexIndex < AssetRenderSection.GetNumVertices(); ++VertexIndex)
					{
						const int32 SkelMeshVertexIndex = SkelMeshVertexOffset + VertexIndex;
						const int32 AssetVertexIndex = AssetVertexOffset + VertexIndex;

						if (UE_SMALL_NUMBER < FVector3f::DistSquared(
							AssetPositionVertexBuffer.VertexPosition(AssetVertexIndex),
							SkelMeshVertices[SkelMeshVertexIndex].Position))
						{
							bVertexPositionsMatch = false;
							break;
						}
					}
					if (bVertexPositionsMatch)
					{
						SkelMeshSection.ClothMappingDataLODs.SetNum(1);
						SkelMeshSection.ClothMappingDataLODs[0] = AssetRenderSection.ClothMappingDataLODs[0];
						MatchingDeformerSectionIndex = DeformerSectionIndex;
						break;
					}
				}
			}
			if (MatchingDeformerSectionIndex == INDEX_NONE && AssetLODRenderData.RenderSections.Num())
			{
				const FText Text = FText::Format(
					LOCTEXT("NoMatchingRenderDeformerSection",
						"No matching render section found in Clothing Data [{0}] Asset [{1}] to copy render deformer data from, even though the asset contains render data."),
					FText::FromString(GetName()),
					FText::FromName(GetAssetBase()->GetFName()));
				ReportBindingIssue(Text);
			}
		}
	}
	if (MatchingDeformerSectionIndex == INDEX_NONE)
	{
		// Calculate the deformer mappings instead if no section was found
		if (!GenerateDeformerMappings(*SkeletalMesh, SkeletalMeshLODModel, SkelMeshSection, AssetLodIndex))
		{
			return true;  // Must return true, this is to avoid breaking the binding; the section stays fully skinned
		}
	}

	// Update the extra deformer mapping LOD bias using this clothing entry
	ClothingAssetUtils::UpdateLODBiasMappings(*this, SkeletalMesh, MeshLodIndex, SectionIndex);

	// Invalidate the skeletal mesh for when the GUID was already set but the mapping data was missing
	// Partially bound sections can only be fixed on the GameThread and from the Persona Editor anyway.
	if (bWasPartiallyBound && IsInGameThread() && !bIsInsideThisMeshBuild)
	{
		SkeletalMesh->InvalidateDeriveDataCacheGUID();
	}

	return true;
}

void UDeformableSKMClothingAssetBase::UnbindFromSkeletalMesh(USkeletalMesh* SkeletalMesh, const int32 MeshLodIndex, const int32 SectionIndex)
{
	if (SkeletalMesh)
	{
		ClothingAssetUtils::UnbindFromSkeletalMesh(*this, *SkeletalMesh, MeshLodIndex, SectionIndex);
	}
}

void UDeformableSKMClothingAssetBase::UpdateAllLODBiasMappings(USkeletalMesh* SkeletalMesh)
{
	check(SkeletalMesh);

	if (FSkeletalMeshModel* const SkeletalMeshModel = SkeletalMesh->GetImportedModel())
	{
		// Iterate through all source LODs with cloth that could lead to upper (raytraced) sections needing some additional mapping
		TIndirectArray<FSkeletalMeshLODModel>& LODModels = SkeletalMeshModel->LODModels;

		for (int32 LODIndex = LODModels.Num() - 1; LODIndex >= 0; --LODIndex)  // Iterate in reverse order to allow shrinking the mapping array first
		{
			// Go through all sections to find the one(s?) that uses this asset and clear the existing bias mappings
			TArray<FSkelMeshSection>& Sections = LODModels[LODIndex].Sections;

			for (int32 SectionIndex = 0; SectionIndex < Sections.Num(); ++SectionIndex)
			{
				if (Sections[SectionIndex].ClothingData.AssetGuid == GetAssetGuid())
				{
					Sections[SectionIndex].ClothMappingDataLODs.SetNum(1);  // Only keep ClothMappingDataLODs[0] that is the same LOD mapping to remove LOD bias mappings

					if (SkeletalMesh->GetSupportRayTracing())  // This conditional is inside the loop so that the SetNum(1) can removed the unused bias mappings
					{
						// Updates the upper LODs mappings of the specified section from this LODIndex
						ClothingAssetUtils::UpdateLODBiasMappings(*this, SkeletalMesh, LODIndex, SectionIndex);
					}
				}
			}
		}
	}
}
#endif  // #if WITH_EDITOR

#undef LOCTEXT_NAMESPACE
