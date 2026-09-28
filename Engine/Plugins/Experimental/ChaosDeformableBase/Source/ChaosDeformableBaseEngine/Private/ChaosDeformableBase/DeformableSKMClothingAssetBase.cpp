// Copyright Epic Games, Inc. All Rights Reserved.

#include "ChaosDeformableBase/DeformableSKMClothingAssetBase.h"
#include "ChaosDeformableBase/DeformableAssetBase.h"
#include "UObject/FortniteMainBranchObjectVersion.h"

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
		if (SkeletalMesh.GetImportedModel() && ClothingAsset.IsValid())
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

void UDeformableSKMClothingAssetBase::Serialize(FArchive& Ar)
{
	Super::Serialize(Ar);

	Ar.UsingCustomVersion(FFortniteMainBranchObjectVersion::GUID);

#if WITH_EDITORONLY_DATA
	if (Ar.IsLoading() &&
		Ar.CustomVer(FFortniteMainBranchObjectVersion::GUID) < FFortniteMainBranchObjectVersion::DeformableSKMClothingAssetModelArray)
	{
PRAGMA_DISABLE_DEPRECATION_WARNINGS
		// Move the pre-array asset and model selection into a single asset model, but only when there was a selection to migrate
		const bool bHasLegacySelection = Asset_DEPRECATED || SimulationModelIndex_DEPRECATED != INDEX_NONE || !SimulationModelId_DEPRECATED.IsEmpty();
		if (bHasLegacySelection && !AssetModels.Num())
		{
			FDeformableSKMClothingAssetModel& Model = AssetModels.AddDefaulted_GetRef();
			Model.SimulationModelIndex = SimulationModelIndex_DEPRECATED;
			Model.SimulationModelId = MoveTemp(SimulationModelId_DEPRECATED);
			Model.Asset = Asset_DEPRECATED;
		}
		SimulationModelIndex_DEPRECATED = INDEX_NONE;
		SimulationModelId_DEPRECATED.Reset();
		Asset_DEPRECATED = nullptr;
PRAGMA_ENABLE_DEPRECATION_WARNINGS
	}
#endif
}

bool UDeformableSKMClothingAssetBase::HasAnySimulationMeshData(const int32 LODIndex) const
{
	for (int32 AssetModelIndex = 0; AssetModelIndex < AssetModels.Num(); ++AssetModelIndex)
	{
		if (ModelHasBindableData(AssetModels[AssetModelIndex].Asset, AssetModels[AssetModelIndex].SimulationModelIndex, LODIndex))
		{
			return true;
		}
	}
	return false;
}

bool UDeformableSKMClothingAssetBase::IsValid() const
{
	for (int32 AssetModelIndex = 0; AssetModelIndex < AssetModels.Num(); ++AssetModelIndex)
	{
		if (AssetModels[AssetModelIndex].SimulationModelIndex != INDEX_NONE)
		{
			return true;
		}
	}
	return false;
}

TArray<FString> UDeformableSKMClothingAssetBase::GetSimulationModelIds() const
{
	using namespace UE::Chaos::Deformable::Private;

	// Union of every asset model's simulation model ids. A picked id is validated per asset model against its own asset.
	TArray<FString> SimulationModelIds;
	for (int32 AssetModelIndex = 0; AssetModelIndex < AssetModels.Num(); ++AssetModelIndex)
	{
		const UChaosDeformableAssetBase* const Asset = AssetModels[AssetModelIndex].Asset;
		const int32 NumSimulationModels = GetNumSimulationModels(Asset);
		for (int32 ModelIndex = 0; ModelIndex < NumSimulationModels; ++ModelIndex)
		{
			if (ModelHasBindableData(Asset, ModelIndex, INDEX_NONE))
			{
				SimulationModelIds.AddUnique(MakeSimulationModelIdString(
					GetSimulationModelNameForIndex(Asset, ModelIndex),
					GetSimulationModelGuidForIndex(Asset, ModelIndex)));
			}
		}
	}
	return SimulationModelIds;
}

void UDeformableSKMClothingAssetBase::RefreshBoneMapping(USkeletalMesh* SkeletalMesh)
{
	TRACE_CPUPROFILER_EVENT_SCOPE(UDeformableSKMClothingAssetBase::RefreshBoneMapping);

	// Remove the transient simulation models. They are always recreated if a bone remap is needed.
	ResetTransientSimulationModels();

	if (!SkeletalMesh)
	{
		return;
	}

	for (int32 AssetModelIndex = 0; AssetModelIndex < AssetModels.Num(); ++AssetModelIndex)
	{
		if (AssetModels[AssetModelIndex].Asset && AssetModels[AssetModelIndex].SimulationModelIndex != INDEX_NONE)
		{
			RebuildTransientSimulationModel(*SkeletalMesh, AssetModelIndex);
		}
	}
}

#if WITH_EDITOR
bool UDeformableSKMClothingAssetBase::ValidateAssetModel(int32 AssetModelIndex, bool& bOutDiscardedMismatchedAsset)
{
	bOutDiscardedMismatchedAsset = false;
	if (!AssetModels.IsValidIndex(AssetModelIndex))
	{
		return false;
	}
	FDeformableSKMClothingAssetModel& Model = AssetModels[AssetModelIndex];

	// Drop a wrong-family asset that the typed accessor reads as null, before resolving its model. The picker does not enforce the family for a paste or a programmatic SetAsset.
	if (Model.Asset && !GetAssetModelAsset(AssetModelIndex))
	{
		UE_LOGF(LogChaosDeformableSKMClothing, Warning, "Clothing Data [%ls]: asset [%ls] is not a valid type for this Clothing Data and has been cleared.",
			*GetName(), *Model.Asset->GetName());
		Model.Asset = nullptr;
		bOutDiscardedMismatchedAsset = true;
	}

	// If the asset has changed, check whether the current specified model still exists in this new asset, otherwise update the model guid
	const UChaosDeformableAssetBase* const Asset = Model.Asset;
	const FGuid SimulationModelGuid = GetSimulationModelGuid(AssetModelIndex);
	FGuid ModelGuid;
	int32 ModelIndex = INDEX_NONE;

	if (Asset)
	{
		if (const int32 NumSimulationModels = GetNumSimulationModels(Asset))
		{
			// Find a matching model GUID
			for (ModelIndex = 0; ModelIndex < NumSimulationModels; ++ModelIndex)
			{
				if (GetSimulationModelGuidForIndex(Asset, ModelIndex) == SimulationModelGuid)
				{
					break;
				}
			}

			if (ModelIndex == NumSimulationModels)
			{
				// Try locate a model with a similar name to update to a valid GUID if possible
				const FName SimulationModelName = GetSimulationModelName(AssetModelIndex);

				for (ModelIndex = 0; ModelIndex < NumSimulationModels; ++ModelIndex)
				{
					if (GetSimulationModelNameForIndex(Asset, ModelIndex) == SimulationModelName)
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

			ModelGuid = GetSimulationModelGuidForIndex(Asset, ModelIndex);
		}
	}

	const bool bChanged = (Model.SimulationModelIndex != ModelIndex) || (SimulationModelGuid != ModelGuid);
	Model.SimulationModelIndex = ModelIndex;
	return bChanged || bOutDiscardedMismatchedAsset;
}

void UDeformableSKMClothingAssetBase::OnAssetChanged(const bool bReregisterComponents, const bool bForceInvalidate)
{
	// Re-resolve every asset model against its asset, clearing any wrong-family assets on the way
	bool bAnyModelChanged = bForceInvalidate;
	bool bAnyMismatchedAssetDiscarded = false;
	for (int32 AssetModelIndex = 0; AssetModelIndex < AssetModels.Num(); ++AssetModelIndex)
	{
		bool bDiscardedMismatchedAsset = false;
		bAnyModelChanged |= ValidateAssetModel(AssetModelIndex, bDiscardedMismatchedAsset);
		bAnyMismatchedAssetDiscarded |= bDiscardedMismatchedAsset;
	}

	// One notification covers a paste of several wrong-family assets; the per-asset details are already logged
	if (bAnyMismatchedAssetDiscarded)
	{
		FNotificationInfo NotificationInfo(LOCTEXT("WarningMismatchedAssetType",
			"An assigned asset is not a valid type for this Clothing Data and has been cleared."));
		NotificationInfo.ExpireDuration = 10.f;
		FSlateNotificationManager::Get().AddNotification(NotificationInfo);
	}

	// Notify the model has changed
	if (bAnyModelChanged)
	{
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

		// Warn when another Clothing Data binds the identical set of assets and models
		auto HasSameAssetModels = [this](const UDeformableSKMClothingAssetBase& Other)
			{
				if (Other.AssetModels.Num() != AssetModels.Num() || !AssetModels.Num())
				{
					return false;
				}
				// Order matters: asset models in a different order recompose differently, so compare pairwise by index
				for (int32 AssetModelIndex = 0; AssetModelIndex < AssetModels.Num(); ++AssetModelIndex)
				{
					if (Other.AssetModels[AssetModelIndex].Asset != AssetModels[AssetModelIndex].Asset ||
						Other.AssetModels[AssetModelIndex].SimulationModelIndex != AssetModels[AssetModelIndex].SimulationModelIndex)
					{
						return false;
					}
				}
				return true;
			};

		for (const UClothingAssetBase* const& MeshClothingAsset : OwnerMesh->GetMeshClothingAssets())
		{
			if (const UDeformableSKMClothingAssetBase* const Other = Cast<const UDeformableSKMClothingAssetBase>(MeshClothingAsset))
			{
				if (Other != this && HasSameAssetModels(*Other))
				{
					const FText Text = FText::Format(
						LOCTEXT("WarningUsingDuplicateAssetModel",
							"Clothing Data [{0}]: these Assets and simulation models are already used by another Clothing Data [{1}].\n"
							"For performance, bind a single Clothing Data to multiple LOD sections instead."),
						FText::FromString(GetName()),
						FText::FromString(Other->GetName()));
					FNotificationInfo NotificationInfo(Text);
					NotificationInfo.ExpireDuration = 10.f;
					FSlateNotificationManager::Get().AddNotification(NotificationInfo);
					UE_LOGF(LogChaosDeformableSKMClothing, Warning, "%ls", *NotificationInfo.Text.Get().ToString());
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
#if WITH_EDITORONLY_DATA
	// The mesh derived data was just cached against the live model guids, so re-sync the stored ids here.
	// Assign directly, no OnModelChanged (would re-enter the build) and no Modify (the ids re-derive every load).
	using namespace UE::Chaos::Deformable::Private;
	for (FDeformableSKMClothingAssetModel& Model : AssetModels)
	{
		Model.SimulationModelId = (Model.SimulationModelIndex >= 0 && Model.SimulationModelIndex < GetNumSimulationModels(Model.Asset)) ?
			MakeSimulationModelIdString(
				GetSimulationModelNameForIndex(Model.Asset, Model.SimulationModelIndex),
				GetSimulationModelGuidForIndex(Model.Asset, Model.SimulationModelIndex)) :
			FString();
	}
#endif
}

void UDeformableSKMClothingAssetBase::SetAsset(const UChaosDeformableAssetBase* InAsset)
{
	if (!AssetModels.Num())
	{
		if (!InAsset)
		{
			return;  // Nothing to assign and no asset model to create
		}
		AssetModels.AddDefaulted();
	}
	FDeformableSKMClothingAssetModel& Model = AssetModels[0];
	if (Model.Asset != InAsset)
	{
		Model.Asset = InAsset;
		constexpr bool bReregisterComponents = true;
		constexpr bool bForceInvalidate = true;  // A new asset rebinds even when it carries the same model index and guid
		OnAssetChanged(bReregisterComponents, bForceInvalidate);  // Validates the entry, clearing InAsset again if it is the wrong family
	}
}

void UDeformableSKMClothingAssetBase::PostEditChangeProperty(FPropertyChangedEvent& PropertyChangedEvent)
{
	Super::PostEditChangeProperty(PropertyChangedEvent);

	const FName PropertyName = PropertyChangedEvent.GetPropertyName();

	if (PropertyName == GET_MEMBER_NAME_CHECKED(FDeformableSKMClothingAssetModel, Asset))
	{
		constexpr bool bReregisterComponents = true;
		constexpr bool bForceInvalidate = true;  // A new asset rebinds even when it carries the same model index and guid
		OnAssetChanged(bReregisterComponents, bForceInvalidate);  // Validates the changed entry, clearing a wrong-family asset
	}
	else if (PropertyName == GET_MEMBER_NAME_CHECKED(UDeformableSKMClothingAssetBase, AssetModels))
	{
		// Enforce the family's asset model limit. Families whose runtime doesn't recompose keep a single asset model.
		const int32 MaxAssetModels = FMath::Max(1, GetMaxAssetModels());
		if (AssetModels.Num() > MaxAssetModels)
		{
			AssetModels.SetNum(MaxAssetModels);
			FNotificationInfo NotificationInfo(FText::Format(
				LOCTEXT("WarningTooManyAssetModels", "This Clothing Data supports at most {0} asset models; the extra asset models were removed."),
				MaxAssetModels));
			NotificationInfo.ExpireDuration = 10.f;
			FSlateNotificationManager::Get().AddNotification(NotificationInfo);
			UE_LOGF(LogChaosDeformableSKMClothing, Warning, "%ls", *NotificationInfo.Text.Get().ToString());
		}

		constexpr bool bReregisterComponents = true;
		constexpr bool bForceInvalidate = true;  // A whole asset model reset or paste bypasses the delta check; force the rebind
		OnAssetChanged(bReregisterComponents, bForceInvalidate);  // Validates every entry, clearing wrong-family assets
	}
#if WITH_EDITORONLY_DATA
	else if (PropertyName == GET_MEMBER_NAME_CHECKED(FDeformableSKMClothingAssetModel, SimulationModelId))
	{
		// Resolve the new model index first, otherwise OnModelChanged rewrites the Id from the stale index and the dropdown selection reverts
		const int32 AssetModelIndex = PropertyChangedEvent.GetArrayIndex(FPropertyChangeEventContainerKey(PropertyChangedEvent.MemberProperty));
		if (AssetModels.IsValidIndex(AssetModelIndex))
		{
			ResolveModelIndexFromId(AssetModelIndex);
		}
		else
		{
			// A change routed without array indices re-resolves every asset model, a no-op for the unchanged ones
			for (int32 ModelIndex = 0; ModelIndex < AssetModels.Num(); ++ModelIndex)
			{
				ResolveModelIndexFromId(ModelIndex);
			}
		}
		OnModelChanged();
	}
#endif
}

void UDeformableSKMClothingAssetBase::ResolveModelIndexFromId(int32 AssetModelIndex)
{
	if (!AssetModels.IsValidIndex(AssetModelIndex))
	{
		return;
	}
	int32& SimulationModelIndex = AssetModels[AssetModelIndex].SimulationModelIndex;
	SimulationModelIndex = INDEX_NONE;
	const UChaosDeformableAssetBase* const Asset = AssetModels[AssetModelIndex].Asset;
	if (!Asset)
	{
		return;
	}
	const FGuid ModelGuid = GetSimulationModelGuid(AssetModelIndex);
	const int32 NumSimulationModels = GetNumSimulationModels(Asset);
	for (int32 ModelIndex = 0; ModelIndex < NumSimulationModels; ++ModelIndex)
	{
		if (GetSimulationModelGuidForIndex(Asset, ModelIndex) == ModelGuid)
		{
			SimulationModelIndex = ModelIndex;
			return;
		}
	}
	// Fallback to a name match when the GUID isn't found
	const FName ModelName = GetSimulationModelName(AssetModelIndex);
	for (int32 ModelIndex = 0; ModelIndex < NumSimulationModels; ++ModelIndex)
	{
		if (GetSimulationModelNameForIndex(Asset, ModelIndex) == ModelName)
		{
			SimulationModelIndex = ModelIndex;
			return;
		}
	}
}

void UDeformableSKMClothingAssetBase::OnModelChanged()
{
#if WITH_EDITORONLY_DATA
	// Update each asset model's model id dropdown from its resolved index
	using namespace UE::Chaos::Deformable::Private;
	for (FDeformableSKMClothingAssetModel& Model : AssetModels)
	{
		Model.SimulationModelId = (Model.SimulationModelIndex != INDEX_NONE) ?
			MakeSimulationModelIdString(GetSimulationModelNameForIndex(Model.Asset, Model.SimulationModelIndex), GetSimulationModelGuidForIndex(Model.Asset, Model.SimulationModelIndex)) :
			FString();
	}
#endif

	// Unbind/rebind clothing with the new GUIDs
	if (USkeletalMesh* const SkeletalMesh = Cast<USkeletalMesh>(GetOuter()))
	{
		FScopedSkeletalMeshPostEditChange ScopedPostEditChange(SkeletalMesh);  // Prevent the skeletal mesh from rebuilding until the unbind/rebind operation is complete

		TArray<ClothingAssetUtils::FClothingAssetMeshBinding> ClothingBindings;
		UE::Chaos::Deformable::Private::UnbindClothingAndBackup(*SkeletalMesh, *this, ClothingBindings);
		UE::Chaos::Deformable::Private::RestoreClothingFromBackup(*SkeletalMesh, *this, ClothingBindings);
		SkeletalMesh->InvalidateDeriveDataCacheGUID();  // Force the render data to rebuild
	}

	// Invalidate the transient simulation models.
	ResetTransientSimulationModels();
}

FGuid UDeformableSKMClothingAssetBase::GetSimulationModelGuid(int32 AssetModelIndex) const
{
#if WITH_EDITORONLY_DATA
	if (!AssetModels.IsValidIndex(AssetModelIndex))
	{
		return FGuid();
	}
	const FString& SimulationModelId = AssetModels[AssetModelIndex].SimulationModelId;
	int32 DashIndex;
	return SimulationModelId.FindLastChar(TEXT('-'), DashIndex) ?
		FGuid(SimulationModelId.RightChop(DashIndex + 1)) : FGuid();
#else
	return FGuid();
#endif
}

FName UDeformableSKMClothingAssetBase::GetSimulationModelName(int32 AssetModelIndex) const
{
#if WITH_EDITORONLY_DATA
	if (!AssetModels.IsValidIndex(AssetModelIndex))
	{
		return FName();
	}
	const FString& SimulationModelId = AssetModels[AssetModelIndex].SimulationModelId;
	int32 DashIndex;
	return SimulationModelId.FindLastChar(TEXT('-'), DashIndex) ?
		FName(SimulationModelId.LeftChop(SimulationModelId.Len() - DashIndex)) : FName();
#else
	return FName();
#endif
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
	auto ReportBindingIssue = [this, bIsInsideThisMeshBuild](const FText& LogText, const FText& NotificationText = FText())
		{
			UE_LOGF(LogChaosDeformableSKMClothing, Warning, "%ls", *LogText.ToString());
			if (!bIsInsideThisMeshBuild)
			{
				WarningNotification(NotificationText.IsEmpty() ? LogText : NotificationText);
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

	// Gather the valid asset models in bind order. This is the order the runtime recomposes the group's data in.
	struct FValidAssetModel
	{
		const UChaosDeformableAssetBase* Asset;
		int32 ModelIndex;
	};
	TArray<FValidAssetModel, TInlineAllocator<1>> ValidAssetModels;
	for (int32 AssetModelIndex = 0; AssetModelIndex < AssetModels.Num(); ++AssetModelIndex)
	{
		const UChaosDeformableAssetBase* const ModelAsset = AssetModels[AssetModelIndex].Asset;
		const int32 ModelIndex = AssetModels[AssetModelIndex].SimulationModelIndex;

		// An asset model that contributes no vertices here must contribute none at runtime, or later asset models' mapping indices shift
		if (!ModelAsset)
		{
			const FText Text = FText::Format(
				LOCTEXT("NoAssetHasBeenSet", "Clothing Data [{0}]: asset model {1} has no Asset assigned, so it will not simulate."),
				FText::FromString(GetName()),
				AssetModelIndex);
			ReportBindingIssue(Text);
			continue;
		}
		if (ModelIndex == INDEX_NONE)
		{
			const FText LogText = FText::Format(
				LOCTEXT("NotASimulationModelOfAssetLog", "Clothing Data [{0}]: asset model {1} Simulation Model [{2}] does not exist in Asset [{3}]."),
				FText::FromString(GetName()),
				AssetModelIndex,
				FText::FromName(GetSimulationModelName(AssetModelIndex)),
				FText::FromName(ModelAsset->GetFName()));
			const FText NotificationText = FText::Format(
				LOCTEXT("NotASimulationModelOfAsset", "Clothing Data [{0}]: a Simulation Model is missing from its Asset, so it will not simulate."),
				FText::FromString(GetName()));
			ReportBindingIssue(LogText, NotificationText);
			continue;
		}
		if (!ModelHasBindableData(ModelAsset, ModelIndex, AssetLodIndex))
		{
			const FText LogText = FText::Format(
				LOCTEXT("EmptySimulationModelLog", "Clothing Data [{0}]: asset model {1} Simulation Model [{2}] of Asset [{3}] has no bindable data for section {4} at LOD{5}."),
				FText::FromString(GetName()),
				AssetModelIndex,
				FText::FromName(GetSimulationModelName(AssetModelIndex)),
				FText::FromName(ModelAsset->GetFName()),
				SectionIndex,
				AssetLodIndex);
			const FText NotificationText = FText::Format(
				LOCTEXT("EmptySimulationModel", "Clothing Data [{0}]: the Asset has fewer simulation LODs than the skeletal mesh has render LODs, so it will not simulate at LOD{1}."),
				FText::FromString(GetName()),
				AssetLodIndex);
			ReportBindingIssue(LogText, NotificationText);
			continue;
		}
		ValidAssetModels.Add({ ModelAsset, ModelIndex });
	}

	if (!ValidAssetModels.Num())
	{
		return true;  // Nothing valid to bind at this LOD; the section stays fully skinned
	}

	// Set the new section bone map, adding every valid asset model's simulation model bones
	TArray<FBoneIndexType> BoneMap = SkelMeshSection.BoneMap;
	for (const FValidAssetModel& ValidAssetModel : ValidAssetModels)
	{
		for (const FName BoneName : GetModelUsedBoneNames(ValidAssetModel.Asset, ValidAssetModel.ModelIndex))
		{
			const int32 BoneIndex = SkeletalMesh->GetRefSkeleton().FindBoneIndex(BoneName);
			if (BoneIndex != INDEX_NONE)
			{
				BoneMap.AddUnique(BoneIndex);
			}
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

	// Set the deformer mappings. A single asset model copies the mapping from the asset's own matching render section; GenerateDeformerMappings builds every other case.
	int32 MatchingDeformerSectionIndex = INDEX_NONE;
	if (ValidAssetModels.Num() == 1)
	{
		const UChaosDeformableAssetBase* const Asset = ValidAssetModels[0].Asset;
		const int32 SimulationModelIndex = ValidAssetModels[0].ModelIndex;
		if (const FSkeletalMeshRenderData* const AssetRenderData = Asset->GetResourceForRendering())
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
					const FText LogText = FText::Format(
						LOCTEXT("NoMatchingRenderDeformerSectionLog",
							"Clothing Data [{0}]: no matching render section in Asset [{1}] to copy render deformer data for section {2} at LOD{3}; the mapping will be recomputed."),
						FText::FromString(GetName()),
						FText::FromName(Asset->GetFName()),
						SectionIndex,
						AssetLodIndex);
					const FText NotificationText = FText::Format(
						LOCTEXT("NoMatchingRenderDeformerSection", "Clothing Data [{0}]: could not reuse the Asset's render mapping, so it will be recomputed."),
						FText::FromString(GetName()));
					ReportBindingIssue(LogText, NotificationText);
				}
			}
		}
	}
	if (MatchingDeformerSectionIndex == INDEX_NONE)
	{
		// Rebuild the deformer mappings from every asset model's authored or computed data if no section was copied
		if (!GenerateDeformerMappings(*SkeletalMesh, SkeletalMeshLODModel, SkelMeshSection, AssetLodIndex))
		{
			return true;  // Must return true, this is to avoid breaking the binding; the section stays fully skinned
		}
	}

	// Update the extra deformer mapping LOD bias using this clothing data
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
				if (Sections[SectionIndex].ClothingData.AssetGuid == GetAssetGuid() && Sections[SectionIndex].HasClothingData())  // A bind with no valid asset model keeps the guid without a mapping to bias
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
