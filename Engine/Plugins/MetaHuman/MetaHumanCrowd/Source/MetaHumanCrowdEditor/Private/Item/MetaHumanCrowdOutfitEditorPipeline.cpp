// Copyright Epic Games, Inc. All Rights Reserved.

#include "Item/MetaHumanCrowdOutfitEditorPipeline.h"

#include "Item/MetaHumanCrowdOutfitPipeline.h"
#include "Item/MetaHumanOutfitPipeline.h"
#include "MetaHumanCrowdEditorLog.h"
#include "MetaHumanCrowdEditorUtilities.h"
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
#include "Serialization/MemoryReader.h"
#include "IO/IoHash.h"
#include "MeshDescription.h"
#include "StaticToSkeletalMeshConverter.h"
#include "Rendering/SkeletalMeshModel.h"

namespace UE::MetaHuman::Private
{
	static const FName OutfitResize_TargetBodyPropertyName("TargetBody");
	static const FName OutfitResize_ResizableOutfitPropertyName("ResizableOutfit");

	// Bump this GUID whenever the outfit fitting logic changes in a way that invalidates cached results.
	static const FGuid OutfitFittingDDCVersion(0x8A3F7B12, 0x4C5E9D01, 0x6B2A8F34, 0x2E9C4A17);

	static UE::DerivedData::FCacheKey MakeOutfitFittingCacheKey(
		const FString& TargetMeshDerivedDataKey,
		const UObject* OutfitAsset,
		const UObject* DataflowAsset,
		const FGuid& BuildCacheGuid)
	{
		using namespace UE::DerivedData;

		FIoHashBuilder KeyHashBuilder;
		KeyHashBuilder.Update(&OutfitFittingDDCVersion, sizeof(OutfitFittingDDCVersion));
		KeyHashBuilder.Update(TargetMeshDerivedDataKey.GetCharArray().GetData(), TargetMeshDerivedDataKey.GetCharArray().Num() * sizeof(TCHAR));

		const FIoHash OutfitHash = CrowdEditorUtilities::HashUObject(OutfitAsset);
		KeyHashBuilder.Update(&OutfitHash, sizeof(OutfitHash));

		const FIoHash DataflowHash = CrowdEditorUtilities::HashUObject(DataflowAsset);
		KeyHashBuilder.Update(&DataflowHash, sizeof(DataflowHash));

		KeyHashBuilder.Update(&BuildCacheGuid, sizeof(BuildCacheGuid));

		FCacheKey CacheKey;
		CacheKey.Bucket = FCacheBucket(TEXT("MetaHumanOutfitFitting"));
		CacheKey.Hash = KeyHashBuilder.Finalize();
		return CacheKey;
	}

	static const UE::DerivedData::FValueId OutfitMeshDescriptionsValueId = UE::DerivedData::FValueId::FromName("OutfitMeshDescriptions");

	static FString MakeOutfitFittingCacheRecordName(const USkeletalMesh* TargetBodyMesh)
	{
		return FString::Format(TEXT("MetaHumanCrowdOutfitFitting_{0}"), { TargetBodyMesh->GetPathName() });
	}

	static void SerializeOutfitMeshDescriptions(
		FArchive& Ar,
		TArray<FMeshDescription>& MeshDescriptions)
	{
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
	}

	// Serializes the MeshDescriptions from a fitted outfit skeletal mesh into the DDC.
	// MeshDescriptions are the source-level geometry representation; the FSkeletalMeshModel
	// (ImportedModel) can be rebuilt from them via InitializeSkeletalMeshFromMeshDescriptions.
	static void StoreOutfitMeshDescriptionsInDDC(
		const UE::DerivedData::FCacheKey& CacheKey,
		const USkeletalMesh* OutfitMesh,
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

		SerializeOutfitMeshDescriptions(Ar, MeshDescriptions);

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

	// Attempts to load cached MeshDescriptions from the DDC and rebuild a full USkeletalMesh
	// from them via InitializeSkeletalMeshFromMeshDescriptions. Non-geometry properties
	// (skeleton) are taken from the source assets rather than being cached.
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
			return false;
		}

		FSharedBuffer CachedData;
		FCacheGetRequest Request;
		Request.Name = MakeOutfitFittingCacheRecordName(TargetBodyMesh);
		Request.Key = CacheKey;
		Request.Policy = ECachePolicy::Default;

		FRequestOwner RequestOwner(EPriority::Blocking);
		Cache->Get(MakeArrayView(&Request, 1), RequestOwner,
			[&CachedData](FCacheGetResponse&& Response)
			{
				if (Response.Status == EStatus::Ok)
				{
					const FCompressedBuffer& CompressedBuffer = Response.Record.GetValue(OutfitMeshDescriptionsValueId).GetData();
					CachedData = CompressedBuffer.Decompress();
				}
			});
		RequestOwner.Wait();

		if (CachedData.IsNull())
		{
			return false;
		}

		FMemoryReaderView Ar(CachedData.GetView(), /*bIsPersistent=*/ true);

		TArray<FMeshDescription> MeshDescriptions;
		SerializeOutfitMeshDescriptions(Ar, MeshDescriptions);

		const int32 NumLODs = MeshDescriptions.Num();

		// Build the skeletal mesh from the cached MeshDescriptions, using the same path
		// as the cache-miss flow (ExportToSkeletalMesh -> InitializeSkeletalMeshFromMeshDescriptions).
		TArray<const FMeshDescription*> MeshDescriptionPtrs;
		MeshDescriptionPtrs.Reserve(NumLODs);
		for (const FMeshDescription& Desc : MeshDescriptions)
		{
			MeshDescriptionPtrs.Add(&Desc);
		}

		FStaticToSkeletalMeshConverter::FInitializationParams Params;
		Params.Materials = OutfitAsset->GetMaterials();
		Params.bRecomputeNormals = false;
		Params.bRecomputeTangents = false;

		if (!FStaticToSkeletalMeshConverter::InitializeSkeletalMeshFromMeshDescriptions(
			OutfitMesh, MeshDescriptionPtrs, OutfitAsset->GetRefSkeleton(), Params))
		{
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

	UChaosOutfitAsset* FittedOutfit = NewObject<UChaosOutfitAsset>();
	FittedOutfit->SetDataflow(OutfitResizeDataflowAsset);

	for (const TPair<FMetaHumanPaletteItemKey, FMetaHumanCrowdOutfitFitTarget>& Pair : OutfitBuildInput.FitTargets)
	{
		if (CompatibleBodies.Num() > 0 && !CompatibleBodies.Contains(Pair.Value.BodyCharacter))
		{
			// This body isn't supported by this outfit
			continue;
		}

		// Build DDC key from: target mesh derived data key, outfit asset, dataflow graph, and version GUID
		const FString TargetMeshDerivedDataKey = Pair.Value.MergedHeadAndBodyMesh->GetDerivedDataKey();
		const UE::DerivedData::FCacheKey CacheKey = UE::MetaHuman::Private::MakeOutfitFittingCacheKey(
			TargetMeshDerivedDataKey, OutfitAsset, OutfitResizeDataflowAsset, Params.BuildCacheGuid);

		USkeletalMesh* OutfitMesh = NewObject<USkeletalMesh>(Params.OuterForGeneratedObjects);

		{
			FScopedSkeletalMeshPostEditChange ScopedSkeletalMeshPostEditChange(OutfitMesh);

			if (!UE::MetaHuman::Private::TryLoadOutfitMeshFromDDC(CacheKey, OutfitMesh, OutfitAsset, Pair.Value.MergedHeadAndBodyMesh))
			{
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
				UE::MetaHuman::Private::StoreOutfitMeshDescriptionsInDDC(CacheKey, OutfitMesh, Pair.Value.MergedHeadAndBodyMesh);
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
