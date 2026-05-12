// Copyright Epic Games, Inc. All Rights Reserved.

#include "ChaosOutfitAsset/OutfitAsset.h"
#if WITH_EDITOR
#include "ChaosClothAsset/ClothEngineTools.h"
#endif
#include "ChaosClothAsset/ClothSimulationModel.h"
#include "ChaosClothAsset/CollectionClothFacade.h"
#include "ChaosOutfitAsset/CollectionOutfitFacade.h"
#include "ChaosOutfitAsset/OutfitAssetPrivate.h"
#include "Dataflow/DataflowContextAssetStore.h"
#include "Engine/SkeletalMesh.h"
#include "Engine/SkinnedAssetAsyncCompileUtils.h"
#include "ProfilingDebugging/ScopedTimers.h"
#include "Rendering/SkeletalMeshRenderData.h"
#if WITH_EDITOR
#include "ChaosOutfitAsset/OutfitAssetBuilder.h"
#include "DerivedDataCacheInterface.h"
#include "Interfaces/ITargetPlatform.h"
#include "Interfaces/ITargetPlatformManagerModule.h"
#include "Rendering/SkeletalMeshLODModel.h"
#include "Rendering/SkeletalMeshModel.h"
#endif

#include UE_INLINE_GENERATED_CPP_BY_NAME(OutfitAsset)

// If Chaos outfit asset derived data needs to be rebuilt (new format, serialization differences, etc.) replace the version GUID below with a new one.
// In case of merge conflicts with DDC versions, you MUST generate a new GUID and set this new GUID as the version.
#define UE_CHAOS_OUTFIT_ASSET_DERIVED_DATA_VERSION TEXT("38712B21FA2B4B3EBC580C4542AC8AC0")

#if WITH_EDITOR
namespace UE::Chaos::OutfitAsset::Private
{
	// Show the piece-GUID portion of the suffix (between "CHAOSOUTFIT_<version>_" and the "_<NumLODs>" separator)
	static FString FormatDDCKeyTail(const FString& Key)
	{
		const int32 FirstUnderscore = Key.Find(TEXT("_"));
		const int32 SecondUnderscore = FirstUnderscore != INDEX_NONE
			? Key.Find(TEXT("_"), ESearchCase::CaseSensitive, ESearchDir::FromStart, FirstUnderscore + 1)
			: INDEX_NONE;
		if (SecondUnderscore == INDEX_NONE)
		{
			return Key;
		}
		const int32 ThirdUnderscore = Key.Find(TEXT("_"), ESearchCase::CaseSensitive, ESearchDir::FromStart, SecondUnderscore + 1);
		return ThirdUnderscore == INDEX_NONE
			? Key.Mid(SecondUnderscore + 1)
			: Key.Mid(SecondUnderscore + 1, ThirdUnderscore - SecondUnderscore - 1);
	}
}
#endif

UChaosOutfitAsset::UChaosOutfitAsset(const FObjectInitializer& ObjectInitializer)
	: Super(ObjectInitializer)
{
PRAGMA_DISABLE_DEPRECATION_WARNINGS
	DataflowInstance.SetDataflowTerminal(TEXT("OutfitAssetTerminal"));
PRAGMA_ENABLE_DEPRECATION_WARNINGS

	// Templates/CDOs are never rendered and shouldn't run the asset Build path.
	// Base class construction already sets up LODInfo[0] and the default reference skeleton,
	// so a template has the minimal valid state without our Build.
	if (!IsTemplate())
	{
		// Init an empty asset with a root bone and empty placeholder render data.
		// When this object is being loaded, defer resource init: Serialize may run off the game thread
		// (async cooked package load) and will replace the placeholder render data, and releasing GPU
		// resources off-thread is illegal. FinishPostLoadInternal will call InitResources on the game
		// thread once the real data is in place. For fresh NewObject paths, init now so the placeholder
		// has valid (empty) GPU buffers and the asset can be safely bound to a component.
		const bool bDeferResourceInit = HasAnyFlags(RF_NeedLoad);
		Build(nullptr, nullptr, bDeferResourceInit);
	}
}

UChaosOutfitAsset::UChaosOutfitAsset(FVTableHelper& Helper)
	: Super(Helper)
{
}

UChaosOutfitAsset::~UChaosOutfitAsset() = default;

bool UChaosOutfitAsset::HasValidClothSimulationModels() const
{
	for (const FChaosOutfitPiece& Piece : Pieces)
	{
		if (Piece.ClothSimulationModel->GetNumLods())
		{
			return true;
		}
	}
	return false;
}

void UChaosOutfitAsset::Build(const TObjectPtr<const UChaosOutfit> InOutfit, UE::Dataflow::IContextAssetStoreInterface* ContextAssetStore, bool bDeferResourceInit)
{
	using namespace UE::Chaos::OutfitAsset;

	FAutoScopedDurationTimer BuildTimer;
	if (InOutfit)
	{
		UE_LOGF(LogChaosOutfitAsset, Display,
			"[%ls] Build start: InOutfit=%ls Pieces=%d.",
			*GetName(),
			*InOutfit->GetName(),
			InOutfit->GetPieces().Num());
	}
	else
	{
		// Verbose: this fires from the constructor's empty-placeholder init for every loaded outfit asset; logging at Display would spam every load.
		UE_LOGF(LogChaosOutfitAsset, Verbose, "[%ls] Build start: empty placeholder.", *GetName());
	}

	// Unregister dependent components, the context will reregister them at the end of the scope
	const FMultiComponentReregisterContext MultiComponentReregisterContext(GetDependentComponents());

	// Stop the rendering
	ReleaseResources();

	// Copy the outfit to this asset
	TUniquePtr<FSkeletalMeshRenderData> TempSkeletalMeshRenderData = MakeUnique<FSkeletalMeshRenderData>();
	FReferenceSkeleton TempReferenceSkeleton;

	if (InOutfit)
	{
		InOutfit->CopyTo(
			Pieces,
			TempReferenceSkeleton,
			TempSkeletalMeshRenderData,
			Materials,
			OutfitCollection);

#if WITH_EDITORONLY_DATA
		if (Outfit != InOutfit)
		{
			const FName UniqueOutfitName = MakeUniqueObjectName(this, UChaosOutfit::StaticClass());
			Outfit = DuplicateObject<UChaosOutfit>(InOutfit, this, UniqueOutfitName);
		}
#endif
		if (ContextAssetStore)
		{
			// Fix up resized material paths
			TMap<FSoftObjectPath, FSoftObjectPath> MaterialPathsToFixUp;
			MaterialPathsToFixUp.Reserve(Materials.Num());

			for (int32 MaterialIndex = 0; MaterialIndex < Materials.Num(); ++MaterialIndex)
			{
				FSkeletalMaterial& Material = Materials[MaterialIndex];
				if (Material.MaterialInterface && Material.MaterialInterface->GetOuter() == GetTransientPackage())
				{
					const FString TransientPathName = Material.MaterialInterface->GetPathName();
					Material.MaterialInterface = Cast<UMaterialInterface>(ContextAssetStore->CommitAsset(TransientPathName));
#if WITH_EDITORONLY_DATA
					if (Outfit)
					{
						Outfit->GetMaterials()[MaterialIndex].MaterialInterface = Material.MaterialInterface;
					}
#endif
					MaterialPathsToFixUp.Emplace(TransientPathName, Material.MaterialInterface ? Material.MaterialInterface->GetPathName() : FString());
				}
			}

			// Fix up cloth collections
			if (MaterialPathsToFixUp.Num())
			{
				auto FixUpPiecesMaterials = [&MaterialPathsToFixUp](TArrayView<FChaosOutfitPiece> PiecesToFixUp)
					{
						using namespace UE::Chaos::ClothAsset;
						for (FChaosOutfitPiece& Piece : PiecesToFixUp)
						{
							for (TSharedRef<const FManagedArrayCollection>& Collection : Piece.Collections)
							{
								TOptional<TSharedRef<FManagedArrayCollection>> FixedUpCollection;
								TOptional<FCollectionClothFacade> FixedUpClothFacade;

								FCollectionClothConstFacade ClothFacade(Collection);
								const TConstArrayView<FSoftObjectPath> RenderMaterialPathNames = ClothFacade.GetRenderMaterialSoftObjectPathName();
								for (int32 PathIndex = 0; PathIndex < RenderMaterialPathNames.Num(); ++PathIndex)
								{
									const FSoftObjectPath& RenderMaterialPathName = RenderMaterialPathNames[PathIndex];
									if (const FSoftObjectPath* MaterialPathToFixUp = MaterialPathsToFixUp.Find(RenderMaterialPathName))
									{
										if (!FixedUpCollection.IsSet())
										{
											FixedUpCollection.Emplace(MakeShared<FManagedArrayCollection>(*Collection));
											FixedUpClothFacade.Emplace(FixedUpCollection.GetValue());
										}
										TArrayView<FSoftObjectPath> FixedUpRenderMaterialPathNames = FixedUpClothFacade->GetRenderMaterialSoftObjectPathName();
										check(FixedUpRenderMaterialPathNames[PathIndex] == RenderMaterialPathName);
							
										FixedUpRenderMaterialPathNames[PathIndex] = *MaterialPathToFixUp;
									}
								}

								if (FixedUpCollection.IsSet())
								{
									Collection = MoveTemp(FixedUpCollection.GetValue());
								}
							}
						}
					};

				// Fix up this outfit's pieces
				FixUpPiecesMaterials(Pieces);

#if WITH_EDITORONLY_DATA
				// Fix up this outfit construction's pieces
				if (Outfit)
				{
					FixUpPiecesMaterials(Outfit->GetPieces());
				}
#endif
			}
		}
	}
	else
	{
		UChaosOutfit::Init(
			Pieces,
			TempReferenceSkeleton,
			TempSkeletalMeshRenderData,
			Materials,
			OutfitCollection);

#if WITH_EDITORONLY_DATA
		Outfit = nullptr;
#endif
	}

	// Populate the body sizes
	const FCollectionOutfitConstFacade OutfitFacade(OutfitCollection);
	const TArray<FSoftObjectPath> OutfitBodyPartsSkeletalMeshes = OutfitFacade.GetOutfitBodyPartsSkeletalMeshPaths();
	Bodies.Reset(OutfitBodyPartsSkeletalMeshes.Num());
	for (const FSoftObjectPath& OutfitBodyPartsSkeletalMesh : OutfitBodyPartsSkeletalMeshes)
	{
		if (USkeletalMesh* const Body = Cast<USkeletalMesh>(OutfitBodyPartsSkeletalMesh.TryLoad()))
		{
			Bodies.Emplace(Body);
		}
	}

	// Set the new reference skeleton
	SetReferenceSkeleton(&TempReferenceSkeleton);

	// Set LODInfo from the outfit data
	const int32 NumLODs = GetNumLODsFromPieces();
	LODInfo.Reset(NumLODs);
	LODInfo.AddDefaulted(NumLODs);

	// Set render data from the merge result
	if (!TempSkeletalMeshRenderData->LODRenderData.Num())
	{
		TempSkeletalMeshRenderData->LODRenderData.Add(new FSkeletalMeshLODRenderData());
		TempSkeletalMeshRenderData->LODRenderData[0].StaticVertexBuffers.PositionVertexBuffer.Init(0);  // Required for serialization
		TempSkeletalMeshRenderData->LODRenderData[0].StaticVertexBuffers.StaticMeshVertexBuffer.Init(0, 0);  // Required for serialization
	}

	ReleaseResourcesFence.Wait();  // Make sure the release resources fence has completed before deleting/replacing the render data
	SetResourceForRendering(MoveTemp(TempSkeletalMeshRenderData));

	CalculateBounds();

#if WITH_EDITOR
	// Store to DDC for future loads
	if (InOutfit)
	{
		StoreDerivedData();
	}
#endif

	if (!bDeferResourceInit)
	{
		if (FApp::CanEverRender())
		{
			InitResources();
		}
		else
		{
			UpdateUVChannelData(false);
		}

		CalculateInvRefMatrices();
	}

	if (InOutfit)
	{
		UE_LOGF(LogChaosOutfitAsset, Display, "[%ls] Build complete in %.1f ms.", *GetName(), BuildTimer.GetTime() * 1000.0);
	}
	else
	{
		UE_LOGF(LogChaosOutfitAsset, Verbose, "[%ls] Build complete (empty placeholder) in %.1f ms.", *GetName(), BuildTimer.GetTime() * 1000.0);
	}

	// Update any components using this asset
	constexpr bool bReregisterComponents = false;  // Do not reregister twice, this is already done at the function scope
	OnAssetChanged(bReregisterComponents);
}

void UChaosOutfitAsset::Serialize(FArchive& Ar)
{
	LLM_SCOPE_BYNAME(TEXT("Physics/Cloth"));
	Super::Serialize(Ar);

	bool bCooked = Ar.IsCooking();

#if WITH_EDITORONLY_DATA
	// Outfit is used to gate legacy asset version, before the asset was cooked and serialized its render data payload.
	// Ar.IsLoadingFromCookedPackage() allows cooked for editor workflows, to reload assets with a cooked (stripped) nullptr Outfit.
	// bCooked makes sure that the cooking serialization never skip bCooked, this matches legacy behavior.
	if (Outfit || Ar.IsLoadingFromCookedPackage() || bCooked)
#endif
	{
		Ar << bCooked;

		if (bCooked && !IsTemplate() && !Ar.IsCountingMemory())  // Counting of these resources are done in GetResourceSizeEx, so skip these when counting memory
		{
			LLM_SCOPE_BYNAME(TEXT("Physics/ClothRendering"));
			if (Ar.IsLoading())
			{
				// The constructor uses bDeferResourceInit so the placeholder render data has no GPU resources.
				// We can replace it directly here, even when Serialize runs off the game thread (async load).
				SetResourceForRendering(MakeUnique<FSkeletalMeshRenderData>());
				GetResourceForRendering()->Serialize(Ar, this);
#if WITH_EDITOR
				// Maintain the linked-list head invariant: head holds the running-platform render data,
				// keyed so that GetPlatformSkeletalMeshRenderData()'s walk finds it for the running platform.
				if (ITargetPlatform* const RunningPlatform = GetTargetPlatformManagerRef().GetRunningTargetPlatform())
				{
					const FString Key = BuildDerivedDataKey(RunningPlatform);
					GetResourceForRendering()->DerivedDataKey = Key;
					UE_LOGF(LogChaosOutfitAsset, Display,
						"[%ls] Serialize: cooked load for [%ls] (key=%ls).",
						*GetName(), *RunningPlatform->PlatformName(),
						*UE::Chaos::OutfitAsset::Private::FormatDDCKeyTail(Key));
				}
				else
				{
					UE_LOGF(LogChaosOutfitAsset, Display,
						"[%ls] Serialize: cooked load (no running platform).", *GetName());
				}
#else
				UE_LOGF(LogChaosOutfitAsset, Display, "[%ls] Serialize: cooked load.", *GetName());
#endif
			}
			else if (Ar.IsSaving())
			{
#if WITH_EDITOR
				// Refuse to cook an unbuilt asset; fail the archive instead of silently writing empty render data
				if (!IsInitialBuildDone())
				{
					UE_LOGF(LogChaosOutfitAsset, Error,
						"[%ls] Serialize: refusing cooked save of unbuilt asset (no DDC entry, no source). The cook will fail for this asset.",
						*GetName());
					Ar.SetError();
					return;
				}

				// Use platform-specific render data when cooking
				constexpr bool bIsSerializeSaving = true;
				const ITargetPlatform* const ArchiveCookingTarget = Ar.CookingTarget();
				FSkeletalMeshRenderData* LocalRenderData;
				if (ArchiveCookingTarget)
				{
					LocalRenderData = &GetPlatformSkeletalMeshRenderData(ArchiveCookingTarget, bIsSerializeSaving);
				}
				else
				{
					const ITargetPlatform* const RunningPlatform = GetTargetPlatformManagerRef().GetRunningTargetPlatform();
					check(RunningPlatform);
					LocalRenderData = &GetPlatformSkeletalMeshRenderData(RunningPlatform, bIsSerializeSaving);
				}
				LocalRenderData->Serialize(Ar, this);
				UE_LOGF(LogChaosOutfitAsset, Display,
					"[%ls] Serialize: cooked save for [%ls] (key=%ls).",
					*GetName(),
					ArchiveCookingTarget ? *ArchiveCookingTarget->PlatformName() : TEXT("(running)"),
					*UE::Chaos::OutfitAsset::Private::FormatDDCKeyTail(LocalRenderData->DerivedDataKey));
#else
				GetResourceForRendering()->Serialize(Ar, this);
#endif
			}
		}
	}
	if (Ar.IsLoading())
	{
		UE::Chaos::OutfitAsset::FCollectionOutfitFacade OutfitFacade(OutfitCollection);
		OutfitFacade.PostSerialize(Ar);
	}
}

void UChaosOutfitAsset::PostLoad()
{
	LLM_SCOPE_BYNAME(TEXT("Physics/Cloth"));
	// Super::PostLoad drives the BeginPostLoadInternal/ExecutePostLoadInternal/FinishPostLoadInternal chain
	Super::PostLoad();
}

#if WITH_EDITOR
void UChaosOutfitAsset::CacheDerivedData(FSkinnedAssetCompilationContext* Context)
{
	TRACE_CPUPROFILER_EVENT_SCOPE(UChaosOutfitAsset::CacheDerivedData);

	// Try DDC fetch for the running platform. On hit, sets render data.
	// On miss, render data is not set, caller should do full Build + StoreDerivedData.
	ITargetPlatform* const RunningPlatform = GetTargetPlatformManagerRef().GetRunningTargetPlatform();
	if (!RunningPlatform)
	{
		UE_LOGF(LogChaosOutfitAsset, Warning, "[%ls] DDC fetch skipped: no running target platform.", *GetName());
		return;
	}

	const FString Key = BuildDerivedDataKey(RunningPlatform);
	TArray<uint8> DerivedData;
	double FetchSeconds = 0.0;
	bool bHit = false;
	{
		FScopedDurationTimer Timer(FetchSeconds);
		bHit = GetDerivedDataCacheRef().GetSynchronous(*Key, DerivedData, GetPathName());
	}

	if (bHit)
	{
		SetResourceForRendering(MakeUnique<FSkeletalMeshRenderData>());
		FMemoryReader Ar(DerivedData, /*bIsPersistent=*/true);
		GetResourceForRendering()->Serialize(Ar, this);
		GetResourceForRendering()->DerivedDataKey = Key;
		UE_LOGF(LogChaosOutfitAsset, Display,
			"[%ls] DDC hit: loaded %d bytes for [%ls] in %.1f ms (key=%ls).",
			*GetName(),
			DerivedData.Num(),
			*RunningPlatform->PlatformName(),
			FetchSeconds * 1000.0,
			*UE::Chaos::OutfitAsset::Private::FormatDDCKeyTail(Key));
	}
	else
	{
		UE_LOGF(LogChaosOutfitAsset, Display,
			"[%ls] DDC miss for [%ls] in %.1f ms (key=%ls).",
			*GetName(),
			*RunningPlatform->PlatformName(),
			FetchSeconds * 1000.0,
			*UE::Chaos::OutfitAsset::Private::FormatDDCKeyTail(Key));
	}
}

void UChaosOutfitAsset::StoreDerivedData()
{
	TRACE_CPUPROFILER_EVENT_SCOPE(UChaosOutfitAsset::StoreDerivedData);

	if (!GetResourceForRendering() || GetResourceForRendering()->LODRenderData.Num() == 0)
	{
		UE_LOGF(LogChaosOutfitAsset, Warning, "[%ls] DDC store skipped: no render data.", *GetName());
		return;
	}

	ITargetPlatform* const RunningPlatform = GetTargetPlatformManagerRef().GetRunningTargetPlatform();
	if (!RunningPlatform)
	{
		UE_LOGF(LogChaosOutfitAsset, Warning, "[%ls] DDC store skipped: no running target platform.", *GetName());
		return;
	}

	const FString Key = BuildDerivedDataKey(RunningPlatform);

	// Skip DDC store for transient/preview assets but still set the head key so IsInitialBuildDone() reports true
	if (GetOutermost() == GetTransientPackage())
	{
		GetResourceForRendering()->DerivedDataKey = Key;
		UE_LOGF(LogChaosOutfitAsset, Verbose, "[%ls] DDC store skipped: transient asset.", *GetName());
		return;
	}

	TArray<uint8> DerivedData;
	double StoreSeconds = 0.0;
	{
		FScopedDurationTimer Timer(StoreSeconds);
		FMemoryWriter Ar(DerivedData, /*bIsPersistent=*/true);
		GetResourceForRendering()->Serialize(Ar, this);
		GetDerivedDataCacheRef().Put(*Key, DerivedData, GetPathName());
	}
	GetResourceForRendering()->DerivedDataKey = Key;

	UE_LOGF(LogChaosOutfitAsset, Display,
		"[%ls] DDC store: %d bytes for [%ls] in %.1f ms (key=%ls).",
		*GetName(), DerivedData.Num(), *RunningPlatform->PlatformName(),
		StoreSeconds * 1000.0, *UE::Chaos::OutfitAsset::Private::FormatDDCKeyTail(Key));
}

void UChaosOutfitAsset::PrepareMeshModel()
{
	const FSkeletalMeshRenderData* const SourceRenderData = GetResourceForRendering();
	const int32 NumLods = (SourceRenderData && SourceRenderData->LODRenderData.Num() > 0) ?
		SourceRenderData->LODRenderData.Num() : 1;

	MeshModel = MakeShared<FSkeletalMeshModel>();
	MeshModel->LODModels.Reset(NumLods);
	for (int32 LodIndex = 0; LodIndex < NumLods; ++LodIndex)
	{
		MeshModel->LODModels.Add(new FSkeletalMeshLODModel());
	}

	UE_LOGF(LogChaosOutfitAsset, Verbose, "[%ls] PrepareMeshModel: NumLODs=%d.", *GetName(), NumLods);
}

void UChaosOutfitAsset::BuildLODModel(FSkeletalMeshRenderData& RenderData, const ITargetPlatform* TargetPlatform, int32 LODIndex)
{
	UE_LOGF(LogChaosOutfitAsset, Verbose,
		"[%ls] BuildLODModel: LOD %d for [%ls].",
		*GetName(),
		LODIndex,
		TargetPlatform ? *TargetPlatform->PlatformName() : TEXT("(null)"));
	// RenderData is the target being built by Cache(), we don't write to it directly.
	// Instead, we populate the MeshModel LOD from the running-platform render data;
	// Cache() then converts the LODModel into platform-specific RenderData.
	check(GetImportedModel() && GetImportedModel()->LODModels.IsValidIndex(LODIndex));
	const FSkeletalMeshRenderData* const SourceRenderData = GetResourceForRendering();
	check(SourceRenderData && SourceRenderData->LODRenderData.IsValidIndex(LODIndex));
	FBuilder::BuildLod(
		GetImportedModel()->LODModels[LODIndex],
		SourceRenderData->LODRenderData[LODIndex],
		TargetPlatform);
}

FString UChaosOutfitAsset::BuildDerivedDataKey(const ITargetPlatform* TargetPlatform)
{
	FString KeySuffix;

	// Include each piece's AssetGuid (captures piece identity and version)
	for (const FChaosOutfitPiece& Piece : Pieces)
	{
		KeySuffix += Piece.AssetGuid.ToString();
	}

	// Number of LODs (stable - derived from pieces, not render data which may not exist at fetch time)
	KeySuffix += TEXT("_");
	KeySuffix += FString::FromInt(GetNumLODsFromPieces());

	// Build settings (GPU bone limits, bone influences, LODInfo GUIDs)
	AppendBuildSettingsToDDCKey(KeySuffix, TargetPlatform);

	return FDerivedDataCacheInterface::BuildCacheKey(
		TEXT("CHAOSOUTFIT"),
		UE_CHAOS_OUTFIT_ASSET_DERIVED_DATA_VERSION,
		*KeySuffix);
}

bool UChaosOutfitAsset::IsInitialBuildDone() const
{
	// The DerivedDataKey is set only after Build->StoreDerivedData, CacheDerivedData (DDC hit), or Serialize cooked-load
	const FSkeletalMeshRenderData* const RenderData = GetResourceForRendering();
	return RenderData && !RenderData->DerivedDataKey.IsEmpty();
}

FSkeletalMeshRenderData& UChaosOutfitAsset::GetPlatformSkeletalMeshRenderData(const ITargetPlatform* TargetPlatform, bool bIsSerializeSaving)
{
	check(TargetPlatform);

	FSkeletalMeshRenderData* const HeadRenderData = GetResourceForRendering();
	check(HeadRenderData);

	if (GetOutermost()->bIsCookedForEditor)
	{
		// Cooked-for-editor packages can't rebuild for other platforms - the head is the only data we have.
		UE_LOGF(LogChaosOutfitAsset, Verbose,
			"[%ls] GetPlatformRenderData: cooked-for-editor, returning head for [%ls].",
			*GetName(),
			*TargetPlatform->PlatformName());
		return *HeadRenderData;
	}

	// Unbuilt asset: no source, no DDC entry, no key on the head. Avoid running Cache() against the empty
	// placeholder for non-host platforms, which would silently produce empty per-platform render data
	if (HeadRenderData->DerivedDataKey.IsEmpty())
	{
		UE_LOGF(LogChaosOutfitAsset, Error,
			"[%ls] GetPlatformRenderData: asset is unbuilt; returning empty head render data for [%ls] (no per-platform Cache).",
			*GetName(), *TargetPlatform->PlatformName());
		return *HeadRenderData;
	}

	// Linked-list invariant: the head's DerivedDataKey is the running platform's key.
	// CacheDerivedData (DDC hit), StoreDerivedData (DDC miss), and Serialize() cooked-load all establish this.
	const ITargetPlatform* const RunningPlatform = GetTargetPlatformManagerRef().GetRunningTargetPlatform();
	check(RunningPlatform);
	const FString RunningPlatformDerivedDataKey = BuildDerivedDataKey(RunningPlatform);
	checkf(HeadRenderData->DerivedDataKey == RunningPlatformDerivedDataKey,
		TEXT("Head linked-list render data must hold the running platform's data."));

	const FString PlatformDerivedDataKey = BuildDerivedDataKey(TargetPlatform);
	FSkeletalMeshRenderData* PlatformRenderData = HeadRenderData;
	while (PlatformRenderData && PlatformRenderData->DerivedDataKey != PlatformDerivedDataKey)
	{
		PlatformRenderData = PlatformRenderData->NextCachedRenderData.Get();
	}

	if (!PlatformRenderData)
	{
		// Prepare the mesh model for BuildLODModel (only needed on cache miss)
		PrepareMeshModel();

		PlatformRenderData = new FSkeletalMeshRenderData();

		FSkinnedAssetBuildContext Context;
		Context.bIsSerializeSaving = bIsSerializeSaving;
		double CacheSeconds = 0.0;
		{
			FScopedDurationTimer Timer(CacheSeconds);
			PlatformRenderData->Cache(TargetPlatform, this, &Context);
		}

		check(PlatformRenderData->DerivedDataKey == PlatformDerivedDataKey);
		// Insert the new platform render data after the head, preserving the head invariant.
		Swap(PlatformRenderData->NextCachedRenderData, HeadRenderData->NextCachedRenderData);
		HeadRenderData->NextCachedRenderData = TUniquePtr<FSkeletalMeshRenderData>(PlatformRenderData);

		UE_LOGF(LogChaosOutfitAsset, Display,
			"[%ls] GetPlatformRenderData: built new for [%ls] in %.1f ms (key=%ls).",
			*GetName(),
			*TargetPlatform->PlatformName(),
			CacheSeconds * 1000.0,
			*UE::Chaos::OutfitAsset::Private::FormatDDCKeyTail(PlatformDerivedDataKey));
	}
	else if (PlatformRenderData == HeadRenderData)
	{
		// Verbose: this is the no-op fast path that fires for every running-platform cook save; logging at Display would spam the cook log.
		UE_LOGF(LogChaosOutfitAsset, Verbose,
			"[%ls] GetPlatformRenderData: reusing running-platform head for [%ls].",
			*GetName(),
			*TargetPlatform->PlatformName());
	}
	else
	{
		UE_LOGF(LogChaosOutfitAsset, Display,
			"[%ls] GetPlatformRenderData: cached hit for [%ls] (key=%ls).",
			*GetName(),
			*TargetPlatform->PlatformName(),
			*UE::Chaos::OutfitAsset::Private::FormatDDCKeyTail(PlatformDerivedDataKey));
	}

	// Free the temporary mesh model, only needed during Cache()
	MeshModel.Reset();

	return *PlatformRenderData;
}

void UChaosOutfitAsset::BeginCacheForCookedPlatformData(const ITargetPlatform* TargetPlatform)
{
	// Intentionally empty, caching is done lazily in IsCachedCookedPlatformDataLoaded
}

bool UChaosOutfitAsset::IsCachedCookedPlatformDataLoaded(const ITargetPlatform* TargetPlatform)
{
	// Don't touch platform render data while an async build is in flight (mirror USkeletalMesh)
	if (IsCompiling())
	{
		UE_LOGF(LogChaosOutfitAsset, Verbose, "[%ls] IsCachedCookedPlatformDataLoaded: waiting on async build.", *GetName());
		return false;
	}
	constexpr bool bIsSerializeSaving = false;
	GetPlatformSkeletalMeshRenderData(TargetPlatform, bIsSerializeSaving);
	return true;
}

void UChaosOutfitAsset::ClearAllCachedCookedPlatformData()
{
	if (GetResourceForRendering())
	{
		GetResourceForRendering()->NextCachedRenderData.Reset();
	}
	MeshModel.Reset();
	UE_LOGF(LogChaosOutfitAsset, Display, "[%ls] Cleared cached cooked platform data.", *GetName());
}

void UChaosOutfitAsset::BeginPostLoadAssetImpl(FSkinnedAssetPostLoadContext& Context)
{
	TRACE_CPUPROFILER_EVENT_SCOPE(UChaosOutfitAsset::BeginPostLoadAssetImpl);

#if WITH_EDITORONLY_DATA
	if (Outfit)
	{
		// IsInitialBuildDone() returns true when the head render data carries a DerivedDataKey,
		// so the constructor's empty placeholder (no key) is treated as not-built.
		const bool bNeedsRenderData = !GetOutermost()->bIsCookedForEditor && !IsInitialBuildDone();
		if (bNeedsRenderData)
		{
			// Try DDC for running platform render data before the expensive Build/merge.
			// Assembly data (Pieces, Materials, OutfitCollection, etc.) is already deserialized from the package.
			CacheDerivedData(&Context);

			if (!IsInitialBuildDone())
			{
				// DDC miss: full rebuild including expensive merge. Build() stores result to DDC.
				// FinishPostLoadInternal handles CalculateInvRefMatrices + InitResources.
				constexpr bool bDeferResourceInit = true;
				Build(Outfit, nullptr, bDeferResourceInit);
			}
		}
		else
		{
			UE_LOGF(LogChaosOutfitAsset, Display, "[%ls] PostLoad: skipped (cooked-for-editor or already built).", *GetName());
		}
	}
	else
#endif // WITH_EDITORONLY_DATA
	{
		if (GetDataflow())
		{
			UE_LOGF(LogChaosOutfitAsset, Display, "[%ls] PostLoad: legacy path (no cached Outfit), re-evaluating Dataflow.", *GetName());
			// Legacy PostLoad: re-evaluate the Dataflow
			if (GetDataflowInstance().UpdateOwnerAsset())
			{
				if (UPackage* const Package = GetOutermost())
				{
					Package->SetDirtyFlag(true);
				}
				UE_LOGF(LogChaosOutfitAsset, Warning, "Outfit Asset [%ls] needs to be re-saved.", *GetName());
			}
		}

		// For legacy assets without source data, try DDC fetch; if that misses too, the asset is left
		// unbuilt and GetPlatformSkeletalMeshRenderData will short-circuit to the empty head per-platform
		if (!IsInitialBuildDone() && !GetOutermost()->bIsCookedForEditor)
		{
			CacheDerivedData(&Context);
			if (!IsInitialBuildDone())
			{
				UE_LOGF(LogChaosOutfitAsset, Error,
					"[%ls] PostLoad: no Outfit, no Dataflow, no DDC entry; asset is unbuilt and cannot produce render data.",
					*GetName());
			}
		}
	}
}
#endif // WITH_EDITOR

FName UChaosOutfitAsset::GetClothSimulationModelName(int32 ModelIndex) const
{
	return Pieces[ModelIndex].Name;
}

TSharedPtr<const FChaosClothSimulationModel> UChaosOutfitAsset::GetClothSimulationModel(int32 ModelIndex) const
{
	return Pieces[ModelIndex].ClothSimulationModel;
}

const TArray<TSharedRef<const FManagedArrayCollection>>& UChaosOutfitAsset::GetCollections(int32 ModelIndex) const
{
	return Pieces[ModelIndex].Collections;
}

const UPhysicsAsset* UChaosOutfitAsset::GetPhysicsAssetForModel(int32 ModelIndex) const
{
	return Pieces[ModelIndex].PhysicsAsset;
}

FGuid UChaosOutfitAsset::GetAssetGuid(int32 ModelIndex) const
{
	return Pieces[ModelIndex].AssetGuid;
}

int32 UChaosOutfitAsset::GetNumLODsFromPieces() const
{
	int32 NumLODs = 0;
	for (const FChaosOutfitPiece& Piece : Pieces)
	{
		NumLODs = FMath::Max(Piece.Collections.Num(), NumLODs);
	}
	return FMath::Max(NumLODs, 1);
}

#if WITH_EDITOR
UChaosClothAssetBase* UChaosOutfitAsset::CreatePreviewAssetCopyImpl(
	UObject* Outer,
	EObjectFlags Flags,
	bool bFilterToSingleSize,
	bool bBuildSimModelRenderData) const
{
	using namespace UE::Chaos::ClothAsset;
	using namespace UE::Chaos::OutfitAsset;

	UChaosOutfitAsset* PreviewAsset = nullptr;

	// Filter to a single body size for multi-size outfits
	const FCollectionOutfitConstFacade OutfitFacade(GetOutfitCollection());
	if (bFilterToSingleSize && OutfitFacade.IsValid() && OutfitFacade.GetNumBodySizes() >= 2)
	{
		const FString& SizeName = OutfitFacade.GetBodySizeName(0);
		if (!SizeName.IsEmpty())
		{
			UChaosOutfit* const FullOutfit = NewObject<UChaosOutfit>();
			FullOutfit->Add(*this);

			UChaosOutfit* const FilteredOutfit = NewObject<UChaosOutfit>();
			FilteredOutfit->Append(*FullOutfit, SizeName);

			PreviewAsset = NewObject<UChaosOutfitAsset>(Outer, StaticClass(), NAME_None, Flags);
			PreviewAsset->Build(FilteredOutfit);
		}
	}

	if (!bBuildSimModelRenderData)
	{
		return PreviewAsset;
	}

	// Build a fresh sim-model preview when the asset to preview has no render data
	const UChaosClothAssetBase* const AssetToPreview = PreviewAsset ? PreviewAsset : this;
	FSkeletalMeshRenderData* const RenderData = AssetToPreview->GetResourceForRendering();
	const bool bHasRenderData = RenderData &&
		RenderData->LODRenderData.Num() &&
		RenderData->LODRenderData[0].GetTotalFaces();

	if (!bHasRenderData && AssetToPreview->HasValidClothSimulationModels())
	{
		if (UChaosClothAssetBase* const SimPreview = CreateSimModelPreviewAsset(
			*AssetToPreview, Outer, Flags, FClothEngineTools::GetSimPreviewMaterial()))
		{
			PreviewAsset = CastChecked<UChaosOutfitAsset>(SimPreview);
		}
	}

	return PreviewAsset;
}
#endif
