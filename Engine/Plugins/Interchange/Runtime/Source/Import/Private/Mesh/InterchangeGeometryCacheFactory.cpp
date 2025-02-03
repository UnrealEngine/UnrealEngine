// Copyright Epic Games, Inc. All Rights Reserved. 

#include "Mesh/InterchangeGeometryCacheFactory.h"

#include "Async/ParallelFor.h"
#include "GeometryCache.h"
#include "GeometryCacheCodecV1.h"
#include "GeometryCacheHelpers.h"
#include "GeometryCacheMeshData.h"
#include "GeometryCacheTrackStreamable.h"
#include "InterchangeCommonPipelineDataFactoryNode.h"
#include "InterchangeGeometryCacheFactoryNode.h"
#include "InterchangeImportCommon.h"
#include "InterchangeImportLog.h"
#include "InterchangeManager.h"
#include "InterchangeSceneNode.h"
#include "InterchangeSourceData.h"
#include "Mesh/InterchangeMeshHelper.h"
#include "Mesh/InterchangeMeshPayloadInterface.h"
#include "Misc/ScopedSlowTask.h"
#include "Nodes/InterchangeBaseNode.h"
#include "Nodes/InterchangeBaseNodeContainer.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(InterchangeGeometryCacheFactory)

#if WITH_EDITORONLY_DATA
#include "EditorFramework/AssetImportData.h"
#endif //WITH_EDITORONLY_DATA

static int32 GGeometryCacheParallelFrameReads = 16;
static FAutoConsoleVariableRef CVarGeometryCacheParallelFrameReads(
	TEXT("Interchange.GeometryCache.ParallelFrameReads"),
	GGeometryCacheParallelFrameReads,
	TEXT("Maximum number of frames to read in parallel")
);

UClass* UInterchangeGeometryCacheFactory::GetFactoryClass() const
{
	return UGeometryCache::StaticClass();
}

UInterchangeFactoryBase::FImportAssetResult UInterchangeGeometryCacheFactory::BeginImportAsset_GameThread(const FImportAssetObjectParams& Arguments)
{
	TRACE_CPUPROFILER_EVENT_SCOPE(UInterchangeGeometryCacheFactory::BeginImportAsset_GameThread);

	FImportAssetResult ImportAssetResult;

	const IInterchangeMeshPayloadInterface* MeshTranslatorPayloadInterface = Cast<IInterchangeMeshPayloadInterface>(Arguments.Translator);
	if (!MeshTranslatorPayloadInterface)
	{
		UE_LOG(LogInterchangeImport, Error, TEXT("Cannot import geometry cache. The translator does not implement IInterchangeMeshPayloadInterface."));
		return ImportAssetResult;
	}

	if (!Arguments.AssetNode || !Arguments.AssetNode->GetObjectClass()->IsChildOf(GetFactoryClass()))
	{
		return ImportAssetResult;
	}

	const UInterchangeGeometryCacheFactoryNode* GeometryCacheFactoryNode = Cast<UInterchangeGeometryCacheFactoryNode>(Arguments.AssetNode);
	if (GeometryCacheFactoryNode == nullptr)
	{
		return ImportAssetResult;
	}

	UObject* ExistingAsset = Arguments.ReimportObject;
	if (!ExistingAsset)
	{
		FSoftObjectPath ReferenceObject;
		if (GeometryCacheFactoryNode->GetCustomReferenceObject(ReferenceObject))
		{
			ExistingAsset = ReferenceObject.TryLoad();
		}
	}

	// Create a new geometry cache or overwrite existing asset, if possible
	UGeometryCache* GeometryCache = nullptr;
	if (!ExistingAsset)
	{
		GeometryCache = NewObject<UGeometryCache>(Arguments.Parent, *Arguments.AssetName, RF_Public | RF_Standalone);
	}
	else
	{
		// This is a reimport, we are just re-updating the source data
		GeometryCache = Cast<UGeometryCache>(ExistingAsset);
		if (GeometryCache)
		{
			GeometryCache->ClearForReimporting();
		}
	}

	if (!GeometryCache)
	{
		if (!Arguments.ReimportObject)
		{
			UE_LOG(LogInterchangeImport, Warning, TEXT("Could not create GeometryCache asset %s."), *Arguments.AssetName);
		}
		return ImportAssetResult;
	}

#if WITH_EDITOR
	GeometryCache->PreEditChange(nullptr);
#endif // WITH_EDITOR

	TArray<FString> MeshUids;
	GeometryCacheFactoryNode->GetTargetNodeUids(MeshUids);

	// Create a track for each mesh to be processed and add it to the GeometryCache
	for (int32 MeshIndex = 0; MeshIndex < MeshUids.Num(); ++MeshIndex)
	{
		const FString& MeshUid = MeshUids[MeshIndex];

		// Extract the mesh name
		// #ueent_todo: Make this more generic as this is currently based on the USD uids
		TArray<FString> MeshUidTokens;
		MeshUid.ParseIntoArray(MeshUidTokens, TEXT("/"));
		FString MeshName = MeshUidTokens[MeshUidTokens.Num() - 1];

		FName CodecName = MakeUniqueObjectName(GeometryCache, UGeometryCacheCodecV1::StaticClass(), FName(MeshName + FString(TEXT("_Codec"))));
		UGeometryCacheCodecV1* Codec = NewObject<UGeometryCacheCodecV1>(GeometryCache, CodecName, RF_Public);

#if WITH_EDITORONLY_DATA
		// #ueent_todo: Expose geometry cache settings
		// Compression settings for good quality
		const float VertexQuantizationPrecision = 0.0005f;
		const int32 UVBits = 16;
		Codec->InitializeEncoder(VertexQuantizationPrecision, UVBits);
#endif

		FName TrackName = MakeUniqueObjectName(GeometryCache, UGeometryCacheTrackStreamable::StaticClass(), FName(MeshName));
		UGeometryCacheTrackStreamable* Track = NewObject<UGeometryCacheTrackStreamable>(GeometryCache, TrackName, RF_Public);

#if WITH_EDITORONLY_DATA
		const bool bForceSingleOptimization = false;
		const bool bCalculateMotionVectors = false;
		const bool bOptimizeIndexBuffers = false;
		Track->BeginCoding(Codec, bForceSingleOptimization, bCalculateMotionVectors, bOptimizeIndexBuffers);
		// EndCoding has to be called from the main thread once all the frame data have been added to the track
#endif

		GeometryCache->AddTrack(Track);

		TArray<FMatrix> Mats;
		Mats.Add(FMatrix::Identity);
		Mats.Add(FMatrix::Identity);

		TArray<float> MatTimes;
		MatTimes.Add(0.0f);
		MatTimes.Add(0.0f);
		Track->SetMatrixSamples(Mats, MatTimes);
	}

	const bool bReimport = Arguments.ReimportObject && GeometryCache;

	//Call the mesh helper to create the missing material and to use the unmatched existing slot with the unmatched import slot
	{
		using namespace UE::Interchange::Private::MeshHelper;
		TMap<FString, FString> SlotMaterialDependencies;
		GeometryCacheFactoryNode->GetSlotMaterialDependencies(SlotMaterialDependencies);
		GeometryCacheFactorySetupAssetMaterialArray(GeometryCache->Materials, GeometryCache->MaterialSlotNames, SlotMaterialDependencies, Arguments.NodeContainer, bReimport);
	}

	FTransform GlobalOffsetTransform = FTransform::Identity;
	if (UInterchangeCommonPipelineDataFactoryNode* CommonPipelineDataFactoryNode = UInterchangeCommonPipelineDataFactoryNode::GetUniqueInstance(Arguments.NodeContainer))
	{
		CommonPipelineDataFactoryNode->GetCustomGlobalOffsetTransform(GlobalOffsetTransform);
	}

	const int32 MaxWorkerThreads = FTaskGraphInterface::Get().GetNumWorkerThreads();
	const int32 NumFrameThreads = FMath::Clamp(MaxWorkerThreads, 1, GGeometryCacheParallelFrameReads);

	// For each mesh, retrieve their payloads (frames) and process them into their respective tracks.
	// The GeometryCache data is processed in the game thread since the payloads are queried in
	// parallel but need to be processed in order. This allows to minimize memory usage since
	// only NumFrameThreads amount of data will be in memory at a time.

	int32 StartFrame = MIN_int32;
	int32 EndFrame = MAX_int32;
	int32 MaterialOffset = 0;
	int32 NumMeshes = MeshUids.Num();
	for (int32 MeshIndex = 0; MeshIndex < NumMeshes; ++MeshIndex)
	{
		const FString& MeshUid = MeshUids[MeshIndex];

		FTransform GlobalMeshTransform;
		const UInterchangeBaseNode* Node = Arguments.NodeContainer->GetNode(MeshUid);
		const UInterchangeGeometryCacheNode* GeometryCacheNode = Cast<const UInterchangeGeometryCacheNode>(Node);
		if (GeometryCacheNode == nullptr)
		{
			// MeshUid must refer to a scene node
			const UInterchangeSceneNode* SceneNode = Cast<const UInterchangeSceneNode>(Node);
			if (!ensure(SceneNode))
			{
				UE_LOG(LogInterchangeImport, Warning, TEXT("Invalid mesh reference when importing GeometryCache asset %s."), *Arguments.AssetName);
				continue;
			}

			// Get the transform from the scene node
			FTransform SceneNodeGlobalTransform;
			if (SceneNode->GetCustomGlobalTransform(Arguments.NodeContainer, GlobalOffsetTransform, SceneNodeGlobalTransform))
			{
				GlobalMeshTransform = SceneNodeGlobalTransform;
			}

			constexpr bool bBakeMeshes = true;
			constexpr bool bBakePivotMeshes = false;
			UE::Interchange::Private::MeshHelper::AddSceneNodeGeometricAndPivotToGlobalTransform(GlobalMeshTransform, SceneNode, bBakeMeshes, bBakePivotMeshes);

			// And get the mesh node which it references
			FString MeshDependencyUid;
			SceneNode->GetCustomAssetInstanceUid(MeshDependencyUid);
			GeometryCacheNode = Cast<UInterchangeGeometryCacheNode>(Arguments.NodeContainer->GetNode(MeshDependencyUid));
		}
		else
		{
			// If we have a mesh that is not reference by a scene node, we must apply the global offset.
			GlobalMeshTransform = GlobalOffsetTransform;
		}

		if (!ensure(GeometryCacheNode))
		{
			UE_LOG(LogInterchangeImport, Warning, TEXT("Invalid mesh reference when importing GeometryCache asset %s."), *Arguments.AssetName);
			continue;
		}

		TOptional<FInterchangeMeshPayLoadKey> OptionalPayLoadKey = GeometryCacheNode->GetPayLoadKey();
		if (!ensure(OptionalPayLoadKey.IsSet()))
		{
			UE_LOG(LogInterchangeImport, Warning, TEXT("Empty mesh reference payload when importing GeometryCache asset %s."), *Arguments.AssetName);
			continue;
		}

		int32 MeshStartFrame = 0;
		GeometryCacheNode->GetCustomStartFrame(MeshStartFrame);
		StartFrame = FMath::Max(StartFrame, MeshStartFrame);

		int32 MeshEndFrame = 0;
		GeometryCacheNode->GetCustomEndFrame(MeshEndFrame);
		EndFrame = FMath::Min(EndFrame, MeshEndFrame);

		double FrameRate = 24.0;
		GeometryCacheNode->GetCustomFrameRate(FrameRate);

		bool bConstantTopology = true;
		GeometryCacheNode->GetCustomHasConstantTopology(bConstantTopology);

		FString MeshName = GeometryCacheNode->GetDisplayLabel();
		FString Title = FString::Format(TEXT("Importing frames for {0} (Mesh {1}/{2})"), { MeshName, MeshIndex + 1,  NumMeshes });
		FScopedSlowTask SlowTask(static_cast<float>((MeshEndFrame + 1) - MeshStartFrame), FText::FromString(Title));
		SlowTask.MakeDialog(true);

		FEvent* FrameWrittenEvent = FPlatformProcess::GetSynchEventFromPool();
		std::atomic<int32> WriteFrameIndex = MeshStartFrame;
		FCriticalSection Mutex;
		float CompletedFrames = 0.0f;

		// Parallel frame read: frame data can be read concurrently but have to be processed in order for AddMeshSample
		ParallelFor(
			NumFrameThreads,
			[MeshStartFrame,
			MeshEndFrame,
			FrameRate,
			&OptionalPayLoadKey,
			&MeshTranslatorPayloadInterface,
			&GlobalMeshTransform,
			MaterialOffset,
			&WriteFrameIndex,
			FrameWrittenEvent,
			&Mutex,
			StreamableTrack = Cast<UGeometryCacheTrackStreamable>(GeometryCache->Tracks[MeshIndex]),
			bConstantTopology,
			&SlowTask,
			&CompletedFrames,
			NumFrameThreads](int32 FrameThreadIndex)
			{
				int32 FrameIndex = MeshStartFrame + FrameThreadIndex;

				while (FrameIndex < MeshEndFrame)
				{
					FInterchangeMeshPayLoadKey PayLoadKey(OptionalPayLoadKey->UniqueId, FrameIndex);
					TOptional<UE::Interchange::FMeshPayloadData> PayloadData = MeshTranslatorPayloadInterface->GetMeshPayloadData(PayLoadKey, GlobalMeshTransform);

					if (PayloadData.IsSet() && !PayloadData->MeshDescription.IsEmpty())
					{
						// Compute the normals and tangents for the mesh
						const float ComparisonThreshold = THRESH_POINTS_ARE_SAME;

						// This function make sure the Polygon Normals Tangents Binormals are computed and also remove degenerated triangle from the render mesh
						// description.
						FStaticMeshOperations::ComputeTriangleTangentsAndNormals(PayloadData->MeshDescription, ComparisonThreshold);

						// Compute any missing normals or tangents.
						// Static meshes always blend normals of overlapping corners.
						EComputeNTBsFlags ComputeNTBsOptions = EComputeNTBsFlags::BlendOverlappingNormals;
						ComputeNTBsOptions |= EComputeNTBsFlags::IgnoreDegenerateTriangles;
						ComputeNTBsOptions |= EComputeNTBsFlags::UseMikkTSpace;

						FStaticMeshOperations::ComputeTangentsAndNormals(PayloadData->MeshDescription, ComputeNTBsOptions);

						// Convert the MeshDescription to MeshData
						FGeometryCacheMeshData MeshData;
						UE::GeometryCache::Utils::GetGeometryCacheMeshDataFromMeshDescription(MeshData, PayloadData->MeshDescription, MaterialOffset, FrameRate);

						// Wait until it's our turn to process this frame.
						while (WriteFrameIndex < FrameIndex)
						{
							const uint32 WaitTimeInMs = 10;
							FrameWrittenEvent->Wait(WaitTimeInMs);
						}

						{
							FScopeLock WriteLock(&Mutex);

#if WITH_EDITORONLY_DATA
							// Add it to the track
							StreamableTrack->AddMeshSample(MeshData, (FrameIndex - MeshStartFrame) / FrameRate, bConstantTopology);
#endif

							// Mark the next frame index as ready for processing.
							++WriteFrameIndex;

							++CompletedFrames;
							if (IsInGameThread())
							{
								SlowTask.EnterProgressFrame(CompletedFrames);
								CompletedFrames = 0.0f;
							}

							FrameWrittenEvent->Trigger();
						}
					}
					// Get new frame index to read for next run cycle
					FrameIndex += NumFrameThreads;
				}
			});

		FPlatformProcess::ReturnSynchEventToPool(FrameWrittenEvent);

		++MaterialOffset;
	}

	GeometryCache->SetFrameStartEnd(StartFrame, EndFrame);

	ImportAssetResult.ImportedObject = GeometryCache;
	return ImportAssetResult;
}

UInterchangeFactoryBase::FImportAssetResult UInterchangeGeometryCacheFactory::ImportAsset_Async(const FImportAssetObjectParams& Arguments)
{
	TRACE_CPUPROFILER_EVENT_SCOPE(UInterchangeGeometryCacheFactory::ImportAsset_Async);

	FImportAssetResult ImportAssetResult;
	if (!Arguments.AssetNode || !Arguments.AssetNode->GetObjectClass()->IsChildOf(GetFactoryClass()))
	{
		return ImportAssetResult;
	}

	UInterchangeGeometryCacheFactoryNode* GeometryCacheFactoryNode = Cast<UInterchangeGeometryCacheFactoryNode>(Arguments.AssetNode);
	if (GeometryCacheFactoryNode == nullptr)
	{
		return ImportAssetResult;
	}

	UObject* GeometryCacheObject = UE::Interchange::FFactoryCommon::AsyncFindObject(GeometryCacheFactoryNode, GetFactoryClass(), Arguments.Parent, Arguments.AssetName);
	if (!GeometryCacheObject)
	{
		UE_LOG(LogInterchangeImport, Error, TEXT("Could not import the GeometryCache asset %s because the asset does not exist."), *Arguments.AssetName);
		return ImportAssetResult;
	}

	UGeometryCache* GeometryCache = Cast<UGeometryCache>(GeometryCacheObject);
	if (!ensure(GeometryCache))
	{
		UE_LOG(LogInterchangeImport, Error, TEXT("Could not cast to GeometryCache asset %s."), *Arguments.AssetName);
		return ImportAssetResult;
	}

	// Getting the file Hash will cache it into the source data
	Arguments.SourceData->GetFileContentHash();

	ImportAssetResult.ImportedObject = GeometryCacheObject;
	return ImportAssetResult;
}

UInterchangeFactoryBase::FImportAssetResult UInterchangeGeometryCacheFactory::EndImportAsset_GameThread(const FImportAssetObjectParams& Arguments)
{
	TRACE_CPUPROFILER_EVENT_SCOPE(UInterchangeGeometryCacheFactory::EndImportAsset_GameThread);

	FImportAssetResult ImportAssetResult;
	if (!Arguments.AssetNode || !Arguments.AssetNode->GetObjectClass()->IsChildOf(GetFactoryClass()))
	{
		return ImportAssetResult;
	}

	UInterchangeGeometryCacheFactoryNode* GeometryCacheFactoryNode = Cast<UInterchangeGeometryCacheFactoryNode>(Arguments.AssetNode);
	if (GeometryCacheFactoryNode == nullptr)
	{
		return ImportAssetResult;
	}

	const UClass* GeometryCacheClass = GeometryCacheFactoryNode->GetObjectClass();
	check(GeometryCacheClass && GeometryCacheClass->IsChildOf(GetFactoryClass()));

	UObject* ExistingAsset = StaticFindObject(nullptr, Arguments.Parent, *Arguments.AssetName);

	UGeometryCache* GeometryCache = Cast<UGeometryCache>(ExistingAsset);
	if (!ensure(GeometryCache))
	{
		UE_LOG(LogInterchangeImport, Error, TEXT("Could not create GeometryCache asset %s."), *Arguments.AssetName);
		return ImportAssetResult;
	}

#if WITH_EDITORONLY_DATA
	// Finalize the coding for all tracks
	for (int32 Index = 0; Index < GeometryCache->Tracks.Num(); ++Index)
	{
		if (UGeometryCacheTrackStreamable* StreamableTrack = Cast<UGeometryCacheTrackStreamable>(GeometryCache->Tracks[Index]))
		{
			StreamableTrack->EndCoding();
		}
	}
#endif

	ImportAssetResult.ImportedObject = GeometryCache;
	return ImportAssetResult;
}

void UInterchangeGeometryCacheFactory::SetupObject_GameThread(const FSetupObjectParams& Arguments)
{
	TRACE_CPUPROFILER_EVENT_SCOPE(UInterchangeGeometryCacheFactory::SetupObject_GameThread);

	Super::SetupObject_GameThread(Arguments);

#if WITH_EDITORONLY_DATA
	if (ensure(Arguments.ImportedObject && Arguments.SourceData))
	{
		// We must call the Update of the asset source file in the main thread because UAssetImportData::Update execute some delegate we do not control
		UGeometryCache* GeometryCache = CastChecked<UGeometryCache>(Arguments.ImportedObject);

		UE::Interchange::FFactoryCommon::FUpdateImportAssetDataParameters UpdateImportAssetDataParameters(GeometryCache, GeometryCache->AssetImportData, Arguments.SourceData, Arguments.NodeUniqueID, Arguments.NodeContainer, Arguments.OriginalPipelines, Arguments.Translator);
		GeometryCache->AssetImportData = UE::Interchange::FFactoryCommon::UpdateImportAssetData(UpdateImportAssetDataParameters);
	}
#endif
}

bool UInterchangeGeometryCacheFactory::GetSourceFilenames(const UObject* Object, TArray<FString>& OutSourceFilenames) const
{
#if WITH_EDITORONLY_DATA
	if (const UGeometryCache* GeometryCache = Cast<UGeometryCache>(Object))
	{
		return UE::Interchange::FFactoryCommon::GetSourceFilenames(GeometryCache->AssetImportData, OutSourceFilenames);
	}
#endif

	return false;
}

bool UInterchangeGeometryCacheFactory::SetSourceFilename(const UObject* Object, const FString& SourceFilename, int32 SourceIndex) const
{
#if WITH_EDITORONLY_DATA
	if (const UGeometryCache* GeometryCache = Cast<UGeometryCache>(Object))
	{
		return UE::Interchange::FFactoryCommon::SetSourceFilename(GeometryCache->AssetImportData, SourceFilename, SourceIndex);
	}
#endif

	return false;
}

void UInterchangeGeometryCacheFactory::BackupSourceData(const UObject* Object) const
{
#if WITH_EDITORONLY_DATA
	if (const UGeometryCache* GeometryCache = Cast<UGeometryCache>(Object))
	{
		UE::Interchange::FFactoryCommon::BackupSourceData(GeometryCache->AssetImportData);
	}
#endif
}

void UInterchangeGeometryCacheFactory::ReinstateSourceData(const UObject* Object) const
{
#if WITH_EDITORONLY_DATA
	if (const UGeometryCache* GeometryCache = Cast<UGeometryCache>(Object))
	{
		UE::Interchange::FFactoryCommon::ReinstateSourceData(GeometryCache->AssetImportData);
	}
#endif
}

void UInterchangeGeometryCacheFactory::ClearBackupSourceData(const UObject* Object) const
{
#if WITH_EDITORONLY_DATA
	if (const UGeometryCache* GeometryCache = Cast<UGeometryCache>(Object))
	{
		UE::Interchange::FFactoryCommon::ClearBackupSourceData(GeometryCache->AssetImportData);
	}
#endif
}
