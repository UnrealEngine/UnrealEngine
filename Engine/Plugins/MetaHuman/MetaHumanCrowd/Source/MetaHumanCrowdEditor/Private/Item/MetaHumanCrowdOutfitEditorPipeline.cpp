// Copyright Epic Games, Inc. All Rights Reserved.

#include "Item/MetaHumanCrowdOutfitEditorPipeline.h"

#include "Item/MetaHumanCrowdOutfitPipeline.h"
#include "Item/MetaHumanOutfitPipeline.h"
#include "Item/MetaHumanOutfitEditorPipeline.h"
#include "MetaHumanCrowdEditorLog.h"
#include "Logging/StructuredLog.h"
#include "MetaHumanCrowdEditorUtilities.h"
#include "MetaHumanHashUtilities.h"
#include "MetaHumanWardrobeItem.h"
#include "Subsystem/MetaHumanCharacterBuild.h"

#include "ChaosOutfitAsset/OutfitAsset.h"
#include "Dataflow/DataflowObject.h"
#include "Engine/SkeletalMesh.h"
#include "SkeletalMeshTypes.h"

#include "DerivedDataCache.h"
#include "DerivedDataCacheKey.h"
#include "DerivedDataRequestOwner.h"
#include "DerivedDataRequestTypes.h"
#include "DerivedDataValueId.h"
#include "Engine/Texture2D.h"
#include "Serialization/MemoryReader.h"
#include "IO/IoHash.h"
#include "MeshDescription.h"
#include "Rendering/SkeletalMeshModel.h"
#include "StaticToSkeletalMeshConverter.h"
#include "UObject/Package.h"

namespace UE::MetaHuman::Private
{
	static const FName OutfitResize_TargetBodyPropertyName("TargetBody");
	static const FName OutfitResize_ResizableOutfitPropertyName("ResizableOutfit");

	// Bump this GUID whenever the outfit fitting logic changes in a way that invalidates cached results.
	static const FGuid OutfitFittingDDCVersion(0xD67F5912, 0xC8C147C6, 0xA95BC9BA, 0xAF10CD7A);

	static UE::DerivedData::FCacheKey MakeOutfitFittingCacheKey(
		const FString& TargetMeshDerivedDataKey,
		const UObject* OutfitAsset,
		const FIoHash& DataflowPackageSavedHash,
		const FGuid& BuildCacheGuid,
		bool bLogDetails = false)
	{
		using namespace UE::DerivedData;

		FIoHashBuilder KeyHashBuilder;
		KeyHashBuilder.Update(&OutfitFittingDDCVersion, sizeof(OutfitFittingDDCVersion));
		KeyHashBuilder.Update(TargetMeshDerivedDataKey.GetCharArray().GetData(), TargetMeshDerivedDataKey.GetCharArray().Num() * sizeof(TCHAR));

		const FIoHash OutfitHash = HashUtilities::HashUObject(OutfitAsset, bLogDetails);
		KeyHashBuilder.Update(&OutfitHash, sizeof(OutfitHash));

		// Use the package saved hash for the dataflow asset instead of hashing its contents,
		// because the dataflow serialization is non-deterministic across loads.
		KeyHashBuilder.Update(&DataflowPackageSavedHash, sizeof(DataflowPackageSavedHash));

		KeyHashBuilder.Update(&BuildCacheGuid, sizeof(BuildCacheGuid));

		FCacheKey CacheKey;
		CacheKey.Bucket = FCacheBucket(TEXT("MetaHumanOutfitFitting"));
		CacheKey.Hash = KeyHashBuilder.Finalize();

		if (bLogDetails)
		{
			UE_LOGFMT(LogMetaHumanCrowdEditor, Log, "MakeOutfitFittingCacheKey inputs:");
			UE_LOGFMT(LogMetaHumanCrowdEditor, Log, "  TargetMeshDerivedDataKey: {TargetMeshDerivedDataKey}", TargetMeshDerivedDataKey);
			UE_LOGFMT(LogMetaHumanCrowdEditor, Log, "  OutfitAsset: {OutfitAsset}", OutfitAsset ? OutfitAsset->GetPathName() : FString(TEXT("null")));
			UE_LOGFMT(LogMetaHumanCrowdEditor, Log, "  DataflowPackageSavedHash: {DataflowPackageSavedHash}", LexToString(DataflowPackageSavedHash));
			UE_LOGFMT(LogMetaHumanCrowdEditor, Log, "  BuildCacheGuid: {BuildCacheGuid}", BuildCacheGuid.ToString());
			UE_LOGFMT(LogMetaHumanCrowdEditor, Log, "  OutfitFittingDDCVersion: {OutfitFittingDDCVersion}", OutfitFittingDDCVersion.ToString());
			UE_LOGFMT(LogMetaHumanCrowdEditor, Log, "  OutfitHash: {OutfitHash}", LexToString(OutfitHash));
			UE_LOGFMT(LogMetaHumanCrowdEditor, Log, "  Final CacheKey Hash: {CacheKeyHash}", LexToString(CacheKey.Hash));
		}

		return CacheKey;
	}

	static const UE::DerivedData::FValueId OutfitMeshDescriptionsValueId = UE::DerivedData::FValueId::FromName("OutfitMeshDescriptions");

	static FString MakeOutfitFittingCacheRecordName(const USkeletalMesh* TargetBodyMesh)
	{
		return FString::Format(TEXT("MetaHumanCrowdOutfitFitting_{0}"), { TargetBodyMesh->GetPathName() });
	}

	static void SerializeOutfitMeshDescriptions(
		FArchive& Ar,
		TArray<FMeshDescription>& MeshDescriptions,
		FReferenceSkeleton& RefSkeleton,
		TArray<int32>& MaterialIndexMapping,
		TArray<FName>& MaterialSlotNames)
	{
		Ar << RefSkeleton;

		int32 NumLODs = MeshDescriptions.Num();
		Ar << NumLODs;

		if (Ar.IsLoading())
		{
			MeshDescriptions.SetNum(NumLODs);
		}

		for (int32 LODIndex = 0; LODIndex < NumLODs; ++LODIndex)
		{
			Ar << MeshDescriptions[LODIndex];
		}

		Ar << MaterialIndexMapping;
		Ar << MaterialSlotNames;
	}

	// Serializes the MeshDescriptions, RefSkeleton, and a material index mapping from a
	// fitted outfit skeletal mesh into the DDC.
	//
	// MeshDescriptions are the source-level geometry representation; the FSkeletalMeshModel
	// (ImportedModel) can be rebuilt from them via InitializeSkeletalMeshFromMeshDescriptions.
	// The RefSkeleton is cached because the fitted outfit's bone poses may differ from the
	// original OutfitAsset's RefSkeleton (different character proportions after fitting).
	//
	// The material index mapping records which entries in OutfitAsset->GetMaterials() correspond
	// to the fitted mesh's material slots. The fitted mesh's materials are a subset of the
	// OutfitAsset's full material list (which contains materials for all body shapes), so we
	// store indices rather than serializing material object references.
	static void StoreOutfitMeshDescriptionsInDDC(
		const UE::DerivedData::FCacheKey& CacheKey,
		const USkeletalMesh* OutfitMesh,
		const UChaosOutfitAsset* OutfitAsset,
		const USkeletalMesh* TargetBodyMesh)
	{
		using namespace UE::DerivedData;

		ICache* Cache = TryGetCache();
		if (!Cache)
		{
			return;
		}

		TArray<uint8> SerializedData;
		FMemoryWriter Ar(SerializedData, /*bIsPersistent=*/ true);

		int32 NumLODs = OutfitMesh->GetNumSourceModels();
		TArray<FMeshDescription> MeshDescriptions;
		MeshDescriptions.Reserve(NumLODs);
		for (int32 LODIndex = 0; LODIndex < NumLODs; ++LODIndex)
		{
			const FMeshDescription* MeshDesc = OutfitMesh->GetMeshDescription(LODIndex);
			if (ensure(MeshDesc))
			{
				MeshDescriptions.Emplace(*MeshDesc);
			}
		}

		// Build a mapping from the fitted mesh's material indices to OutfitAsset's material
		// indices. The fitted mesh only contains materials for one body shape, while the
		// OutfitAsset contains materials for all body shapes. We match by material object
		// pointer since slot names are not unique across body shapes.
		const TArray<FSkeletalMaterial>& FittedMaterials = OutfitMesh->GetMaterials();
		const TArray<FSkeletalMaterial>& AssetMaterials = OutfitAsset->GetMaterials();

		TArray<int32> MaterialIndexMapping;
		TArray<FName> MaterialSlotNames;
		MaterialIndexMapping.Reserve(FittedMaterials.Num());
		MaterialSlotNames.Reserve(FittedMaterials.Num());
		for (int32 FittedIdx = 0; FittedIdx < FittedMaterials.Num(); ++FittedIdx)
		{
			int32 MappedIndex = INDEX_NONE;
			for (int32 AssetIdx = 0; AssetIdx < AssetMaterials.Num(); ++AssetIdx)
			{
				if (AssetMaterials[AssetIdx].MaterialInterface == FittedMaterials[FittedIdx].MaterialInterface)
				{
					MappedIndex = AssetIdx;
					break;
				}
			}
			MaterialIndexMapping.Add(MappedIndex);
			MaterialSlotNames.Add(FittedMaterials[FittedIdx].MaterialSlotName);
		}

		FReferenceSkeleton RefSkeleton = OutfitMesh->GetRefSkeleton();
		SerializeOutfitMeshDescriptions(Ar, MeshDescriptions, RefSkeleton, MaterialIndexMapping, MaterialSlotNames);

		FCacheRecordBuilder RecordBuilder(CacheKey);
		FValue Value = FValue::Compress(FSharedBuffer::MakeView(SerializedData.GetData(), SerializedData.Num()));
		RecordBuilder.AddValue(OutfitMeshDescriptionsValueId, MoveTemp(Value));

		FRequestOwner RequestOwner(EPriority::Normal);
		FCachePutRequest PutRequest = {
			FSharedString(MakeOutfitFittingCacheRecordName(TargetBodyMesh)),
			RecordBuilder.Build(),
			ECachePolicy::Default
		};
		Cache->Put(MakeArrayView(&PutRequest, 1), RequestOwner, [](FCachePutResponse&&) {});
		RequestOwner.Wait();
	}

	// Attempts to load cached MeshDescriptions, RefSkeleton, and material index mapping from
	// the DDC and rebuild a full USkeletalMesh from them via InitializeSkeletalMeshFromMeshDescriptions.
	// Materials are reconstructed from OutfitAsset->GetMaterials() using the cached index mapping.
	// The RefSkeleton comes from the cache since the fitting process may adjust bone poses
	// to match the target body proportions.
	static bool TryLoadOutfitMeshFromDDC(
		const UE::DerivedData::FCacheKey& CacheKey,
		USkeletalMesh* OutfitMesh,
		const UChaosOutfitAsset* OutfitAsset,
		const USkeletalMesh* TargetBodyMesh)
	{
		using namespace UE::DerivedData;

		ICache* Cache = TryGetCache();
		if (!Cache)
		{
			UE_LOGFMT(LogMetaHumanCrowdEditor, Warning, "TryLoadOutfitMeshFromDDC: Failed - DDC cache interface not available (TryGetCache returned null)");
			return false;
		}

		FSharedBuffer CachedData;
		EStatus ResponseStatus = EStatus::Error;
		FCacheGetRequest Request;
		Request.Name = MakeOutfitFittingCacheRecordName(TargetBodyMesh);
		Request.Key = CacheKey;
		Request.Policy = ECachePolicy::Default;

		FRequestOwner RequestOwner(EPriority::Blocking);
		Cache->Get(MakeArrayView(&Request, 1), RequestOwner,
			[&CachedData, &ResponseStatus](FCacheGetResponse&& Response)
			{
				ResponseStatus = Response.Status;
				if (Response.Status == EStatus::Ok)
				{
					const FCompressedBuffer& CompressedBuffer = Response.Record.GetValue(OutfitMeshDescriptionsValueId).GetData();
					CachedData = CompressedBuffer.Decompress();
				}
			});
		RequestOwner.Wait();

		if (CachedData.IsNull())
		{
			UE_LOGFMT(LogMetaHumanCrowdEditor, Warning, "TryLoadOutfitMeshFromDDC: Failed - DDC Get returned no data (Status={Status}) for record '{RecordName}', key hash {KeyHash}",
				static_cast<int32>(ResponseStatus), Request.Name, LexToString(CacheKey.Hash));
			return false;
		}

		FMemoryReaderView Ar(CachedData.GetView(), /*bIsPersistent=*/ true);

		TArray<FMeshDescription> MeshDescriptions;
		FReferenceSkeleton CachedRefSkeleton;
		TArray<int32> MaterialIndexMapping;
		TArray<FName> CachedMaterialSlotNames;
		SerializeOutfitMeshDescriptions(Ar, MeshDescriptions, CachedRefSkeleton, MaterialIndexMapping, CachedMaterialSlotNames);

		const int32 NumLODs = MeshDescriptions.Num();

		// Reconstruct the fitted mesh's material list from the cached index mapping.
		// The mapping records which entries in OutfitAsset->GetMaterials() correspond to
		// each material slot in the fitted mesh (which is a body shape-specific subset).
		const TArray<FSkeletalMaterial>& AssetMaterials = OutfitAsset->GetMaterials();
		TArray<FSkeletalMaterial> FittedMaterials;
		FittedMaterials.Reserve(MaterialIndexMapping.Num());
		for (int32 MappingIdx = 0; MappingIdx < MaterialIndexMapping.Num(); ++MappingIdx)
		{
			const int32 AssetIndex = MaterialIndexMapping[MappingIdx];
			if (!AssetMaterials.IsValidIndex(AssetIndex))
			{
				UE_LOGFMT(LogMetaHumanCrowdEditor, Error,
					"TryLoadOutfitMeshFromDDC: Cached material index {Index} out of range (asset has {Count} materials) - cache is stale",
					AssetIndex, AssetMaterials.Num());
				return false;
			}

			const FName ExpectedSlotName = CachedMaterialSlotNames.IsValidIndex(MappingIdx)
				? CachedMaterialSlotNames[MappingIdx]
				: NAME_None;
			const FName ActualSlotName = AssetMaterials[AssetIndex].MaterialSlotName;
			if (ExpectedSlotName != ActualSlotName)
			{
				UE_LOGFMT(LogMetaHumanCrowdEditor, Error,
					"TryLoadOutfitMeshFromDDC: Material slot name mismatch at index {Index}: cached={Cached}, asset={Asset} - cache is stale",
					AssetIndex, ExpectedSlotName, ActualSlotName);
				return false;
			}

			FittedMaterials.Add(AssetMaterials[AssetIndex]);
		}

		// Build the skeletal mesh from the cached MeshDescriptions, using the same path
		// as the cache-miss flow (ExportToSkeletalMesh -> InitializeSkeletalMeshFromMeshDescriptions).
		TArray<const FMeshDescription*> MeshDescriptionPtrs;
		MeshDescriptionPtrs.Reserve(NumLODs);
		for (const FMeshDescription& Desc : MeshDescriptions)
		{
			MeshDescriptionPtrs.Add(&Desc);
		}

		FStaticToSkeletalMeshConverter::FInitializationParams Params;
		Params.Materials = FittedMaterials;
		Params.bRecomputeNormals = false;
		Params.bRecomputeTangents = false;

		// Use the RefSkeleton that was cached alongside the MeshDescriptions. This is the
		// fitted outfit's RefSkeleton, which may differ from OutfitAsset->GetRefSkeleton()
		// when the fitting process adjusts bone poses to match the target body proportions.
		if (!FStaticToSkeletalMeshConverter::InitializeSkeletalMeshFromMeshDescriptions(
			OutfitMesh, MeshDescriptionPtrs, CachedRefSkeleton, Params))
		{
			UE_LOGFMT(LogMetaHumanCrowdEditor, Warning, "TryLoadOutfitMeshFromDDC: Failed - InitializeSkeletalMeshFromMeshDescriptions returned false (NumLODs={NumLODs}, Outfit={Outfit})",
				NumLODs, OutfitAsset->GetPathName());
			return false;
		}

		OutfitMesh->SetSkeleton(const_cast<USkeleton*>(TargetBodyMesh->GetSkeleton()));

		return true;
	}
}

UMetaHumanCrowdOutfitEditorPipeline::UMetaHumanCrowdOutfitEditorPipeline()
{
	Specification = CreateDefaultSubobject<UMetaHumanCharacterEditorPipelineSpecification>("Specification");
	Specification->BuildInputStruct = FMetaHumanCrowdOutfitBuildInput::StaticStruct();
}

UE::Tasks::TTask<FMetaHumanPaletteBuiltData> UMetaHumanCrowdOutfitEditorPipeline::BuildItem(const FBuildItemParams& Params) const
{
	const UMetaHumanCrowdOutfitPipeline* RuntimePipeline = Cast<UMetaHumanCrowdOutfitPipeline>(GetRuntimePipeline());
	if (!RuntimePipeline)
	{
		UE_LOGFMT(LogMetaHumanCrowdEditor, Error, "Runtime pipeline for item {ItemPath} must be a UMetaHumanCrowdOutfitPipeline", Params.ItemPath.ToDebugString());
		
		return UE::Tasks::MakeCompletedTask<FMetaHumanPaletteBuiltData>();
	}

	if (!Params.BuildInput.GetPtr<FMetaHumanCrowdOutfitBuildInput>())
	{
		UE_LOGFMT(LogMetaHumanCrowdEditor, Error, "Build input not provided to Crowd Outfit pipeline during build");
		
		return UE::Tasks::MakeCompletedTask<FMetaHumanPaletteBuiltData>();
	}

	const UObject* LoadedAsset = Params.WardrobeItem->PrincipalAsset.LoadSynchronous();
	const UChaosOutfitAsset* OutfitAsset = Cast<UChaosOutfitAsset>(LoadedAsset);
	if (!OutfitAsset)
	{
		UE_LOGFMT(LogMetaHumanCrowdEditor, Error, "Crowd Outfit pipeline failed to load Outfit {Outfit} during build", Params.WardrobeItem->PrincipalAsset.ToString());
		
		return UE::Tasks::MakeCompletedTask<FMetaHumanPaletteBuiltData>();
	}

	const FMetaHumanCrowdOutfitBuildInput& OutfitBuildInput = Params.BuildInput.Get<FMetaHumanCrowdOutfitBuildInput>();

	FMetaHumanPaletteBuiltData BuiltDataResult;
	FMetaHumanPipelineBuiltData& OutfitBuiltData = BuiltDataResult.ItemBuiltData.Edit().Add(Params.ItemPath);
	OutfitBuiltData.DefaultUnpackSubfolder = FString::Format(TEXT("Outfits/{0}"), { LoadedAsset->GetName() });

	FMetaHumanCrowdOutfitBuildOutput& OutfitBuildOutput = OutfitBuiltData.BuildOutput.InitializeAs<FMetaHumanCrowdOutfitBuildOutput>();

	// Fetch the body hidden face map from the source outfit's editor pipeline
	if (RuntimePipeline->SourceOutfitItem)
	{
		const UMetaHumanOutfitEditorPipeline* SourceEditorPipeline = Cast<UMetaHumanOutfitEditorPipeline>(
			RuntimePipeline->SourceOutfitItem->GetEditorPipeline());
		if (SourceEditorPipeline
			&& SourceEditorPipeline->BodyHiddenFaceMapTexture.Texture
			&& SourceEditorPipeline->BodyHiddenFaceMapTexture.Texture->Source.IsValid())
		{
			OutfitBuildOutput.BodyHiddenFaceMap = SourceEditorPipeline->BodyHiddenFaceMapTexture;
		}
	}

	UChaosOutfitAsset* FittedOutfit = NewObject<UChaosOutfitAsset>();
	FittedOutfit->SetDataflow(OutfitBuildInput.OutfitResizeDataflowAsset);

	for (const TPair<FMetaHumanPaletteItemKey, FMetaHumanCrowdOutfitFitTarget>& Pair : OutfitBuildInput.FitTargets)
	{
		if (CompatibleBodies.Num() > 0 && !CompatibleBodies.Contains(Pair.Value.BodyCharacter))
		{
			// This body isn't supported by this outfit
			continue;
		}

		// Build DDC key from: target mesh derived data key, outfit asset, dataflow package hash, and version GUID.
		//
		// The dataflow asset's serialization contains non-deterministic data that changes on
		// every load, so we cannot hash its contents directly. Instead we use the package's
		// saved hash which is a hash of its file contents. If the dataflow package has been
		// modified in memory, the saved hash no longer represents the current state, so we 
		// skip DDC entirely and always rebuild.
		const FString TargetMeshDerivedDataKey = Pair.Value.MergedHeadAndBodyMesh->GetDerivedDataKey();

		const UPackage* DataflowPackage = OutfitBuildInput.OutfitResizeDataflowAsset ? OutfitBuildInput.OutfitResizeDataflowAsset->GetPackage() : nullptr;
		const bool bDataflowPackageDirty = DataflowPackage && DataflowPackage->IsDirty();
		const FIoHash DataflowPackageSavedHash = DataflowPackage ? DataflowPackage->GetSavedHash() : FIoHash();
		const bool bUseDDC = !bDataflowPackageDirty;

		UE::DerivedData::FCacheKey CacheKey;
		if (bUseDDC)
		{
			CacheKey = UE::MetaHuman::Private::MakeOutfitFittingCacheKey(
				TargetMeshDerivedDataKey, OutfitAsset, DataflowPackageSavedHash, Params.BuildCacheGuid);
		}

		USkeletalMesh* OutfitMesh = NewObject<USkeletalMesh>(Params.OuterForGeneratedObjects);

		{
			FScopedSkeletalMeshPostEditChange ScopedSkeletalMeshPostEditChange(OutfitMesh);

			if (bDataflowPackageDirty)
			{
				UE_LOGFMT(LogMetaHumanCrowdEditor, Log, "Dataflow package '{DataflowPackage}' is dirty - DDC disabled for this outfit fit",
					DataflowPackage ? DataflowPackage->GetName() : FString(TEXT("null")));
			}

			if (!bUseDDC || !UE::MetaHuman::Private::TryLoadOutfitMeshFromDDC(CacheKey, OutfitMesh, OutfitAsset, Pair.Value.MergedHeadAndBodyMesh))
			{
				if (bUseDDC)
				{
					// Re-compute the cache key with logging to diagnose why the DDC missed
					UE::MetaHuman::Private::MakeOutfitFittingCacheKey(
						TargetMeshDerivedDataKey, OutfitAsset, DataflowPackageSavedHash, Params.BuildCacheGuid, /*bLogDetails=*/ true);
				}

				// DDC miss: generate the fitted outfit mesh from scratch

				// Generate fitted Outfit Asset
				{
					FDataflowVariableOverrides& FittedOutfitVariableOverrides = FittedOutfit->GetDataflowInstance().GetVariableOverrides();

					FittedOutfitVariableOverrides.OverrideVariableObject(UE::MetaHuman::Private::OutfitResize_TargetBodyPropertyName, Pair.Value.MergedHeadAndBodyMesh);
					FittedOutfitVariableOverrides.OverrideVariableObject(UE::MetaHuman::Private::OutfitResize_ResizableOutfitPropertyName, OutfitAsset);

					FittedOutfitVariableOverrides.OverrideVariableBool("TransferSkinWeights", true);
					FittedOutfitVariableOverrides.OverrideVariableBool("GenerateLOD0Only", false);
					FittedOutfitVariableOverrides.OverrideVariableBool("StripSimMesh", true);

					FittedOutfit->GetDataflowInstance().UpdateOwnerAsset(true);
				}

				// Convert fitted Outfit to skeletal mesh
				//
				// This step could be skipped for Preview and the fitted Outfit could be used directly. 
				// It's required for Production, as Outfits can't be cooked.
				if (!FittedOutfit->ExportToSkeletalMesh(*OutfitMesh))
				{
					continue;
				}

				OutfitMesh->SetSkeleton(Pair.Value.MergedHeadAndBodyMesh->GetSkeleton());

				// Cache the fitted model geometry before any post-processing (LOD stripping,
				// bone removal, Nanite, etc.) so those settings can change without invalidating the cache.
				if (bUseDDC)
				{
					UE::MetaHuman::Private::StoreOutfitMeshDescriptionsInDDC(CacheKey, OutfitMesh, OutfitAsset, Pair.Value.MergedHeadAndBodyMesh);
				}
			}

			// Post-process the mesh on both cache hit and miss paths.
			FMetaHumanCharacterEditorBuild::StripLODsFromMesh(OutfitMesh, OutfitBuildInput.LODsToKeep);

			if (OutfitBuildInput.TargetSkeleton)
			{
				if (!UE::MetaHuman::CrowdEditorUtilities::TryRebindToSkeleton(OutfitMesh, OutfitBuildInput.TargetSkeleton))
				{
					return UE::Tasks::MakeCompletedTask<FMetaHumanPaletteBuiltData>();
				}
			}

			if (OutfitBuildInput.bGenerateNaniteMeshes)
			{
				UE::MetaHuman::CrowdEditorUtilities::SafeEnableNanite(OutfitMesh);
			}

			UE::MetaHuman::CrowdEditorUtilities::SetOptimizeForInstancing(OutfitMesh);
		}

		// Populate LODMaterialMap to redirect duplicate-name slots to the first occurrence.
		// The outfit Dataflow concatenates material slots per-LOD, leaving multiple slots
		// with the same name. After LOD stripping, the surviving section's MaterialIndex
		// may point at a duplicate (e.g. index 2 instead of 0). Populating LODMaterialMap
		// tells the renderer to use slot 0 (where the material pipeline applies overrides)
		// regardless of which duplicate Section.MaterialIndex happens to reference.
		{
			const TArray<FSkeletalMaterial>& Materials = OutfitMesh->GetMaterials();
			TMap<FName, int32> FirstSlotForName;
			for (int32 SlotIndex = 0; SlotIndex < Materials.Num(); ++SlotIndex)
			{
				FirstSlotForName.FindOrAdd(Materials[SlotIndex].MaterialSlotName, SlotIndex);
			}

			const int32 NumLODs = OutfitMesh->GetLODNum();
			for (int32 LODIndex = 0; LODIndex < NumLODs; ++LODIndex)
			{
				FSkeletalMeshLODInfo* LODInfo = OutfitMesh->GetLODInfo(LODIndex);
				if (LODInfo->LODMaterialMap.IsEmpty())
				{
					const FSkeletalMeshLODModel& LODModel = OutfitMesh->GetImportedModel()->LODModels[LODIndex];
					LODInfo->LODMaterialMap.SetNum(LODModel.Sections.Num());
					for (int32 SectionIndex = 0; SectionIndex < LODModel.Sections.Num(); ++SectionIndex)
					{
						const int32 OriginalMaterialIndex = LODModel.Sections[SectionIndex].MaterialIndex;
						const FName SlotName = Materials.IsValidIndex(OriginalMaterialIndex)
							? Materials[OriginalMaterialIndex].MaterialSlotName
							: NAME_None;
						const int32* CanonicalIndex = FirstSlotForName.Find(SlotName);
						LODInfo->LODMaterialMap[SectionIndex] = CanonicalIndex ? *CanonicalIndex : OriginalMaterialIndex;
					}
				}
			}
		}
		OutfitBuildOutput.BodyToOutfitMeshMap.Add(Pair.Key, OutfitMesh);
		// Try to keep the asset name short by leaving the outfit name out of it, since the 
		// outfit name is already part of the folder path.
		OutfitBuiltData.Metadata.Emplace(OutfitMesh, OutfitBuiltData.DefaultUnpackSubfolder, FString::Format(TEXT("SKM_Outfit_{0}"), { Pair.Key.ToAssetNameString() }));
	}

	// Generate Assembly Parameters
	if (RuntimePipeline->SourceOutfitItem)
	{
		if (const UMetaHumanOutfitPipeline* SourcePipeline = Cast<UMetaHumanOutfitPipeline>(RuntimePipeline->SourceOutfitItem->GetPipeline()))
		{
			const TArray<FSkeletalMaterial>& MaterialSections = OutfitAsset->GetMaterials();

			UE::MetaHuman::MaterialUtils::GenerateAssemblyParameters(
				SourcePipeline->OverrideMaterials,
				SourcePipeline->RuntimeMaterialParameters,
				MaterialSections.Num(),
				UE::MetaHuman::MaterialUtils::MakeFetchSlotNameDelegate(MaterialSections),
				UE::MetaHuman::MaterialUtils::MakeFetchSlotMaterialDelegate(MaterialSections),
				OutfitBuiltData.AssemblyParameters);
		}
	}

	return UE::Tasks::MakeCompletedTask<FMetaHumanPaletteBuiltData>(MoveTemp(BuiltDataResult));
}

TNotNull<const UMetaHumanCharacterEditorPipelineSpecification*> UMetaHumanCrowdOutfitEditorPipeline::GetSpecification() const
{
	return Specification;
}
