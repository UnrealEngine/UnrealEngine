// Copyright Epic Games, Inc. All Rights Reserved.

#include "Item/MetaHumanCrowdGroomEditorPipeline.h"

#include "Item/MetaHumanCrowdGroomPipeline.h"
#include "Item/MetaHumanMaterialPipelineCommon.h"
#include "MetaHumanCrowdEditorLog.h"
#include "MetaHumanCrowdEditorUtilities.h"
#include "MetaHumanHashUtilities.h"
#include "MetaHumanWardrobeItem.h"
#include "Subsystem/MetaHumanCharacterBuild.h"

#include "Logging/StructuredLog.h"
#include "GroomBindingAsset.h"
#include "GroomAsset.h"
#include "GroomRBFDeformer.h"
#include "Interfaces/ITargetPlatform.h"
#include "Interfaces/ITargetPlatformManagerModule.h"
#include "AssetCompilingManager.h"
#include "Engine/StaticMesh.h"
#include "Engine/SkeletalMesh.h"
#include "SkeletalMeshTypes.h"
#include "StaticToSkeletalMeshConverter.h"
#include "ReferenceSkeleton.h"
#include "Materials/MaterialInstanceConstant.h"
#include "Engine/Texture2D.h"
#include "MeshDescription.h"
#include "StaticMeshOperations.h"
#include "StaticMeshAttributes.h"
#include "SkeletalMeshAttributes.h"
#include "Math/NumericLimits.h"
#include "Async/ParallelFor.h"
#include "DerivedDataCache.h"
#include "DerivedDataCacheKey.h"
#include "DerivedDataRequestOwner.h"
#include "DerivedDataRequestTypes.h"
#include "DerivedDataValueId.h"
#include "IO/IoHash.h"
#include "Serialization/MemoryReader.h"

namespace UE::MetaHuman::Private
{
	// Bump this GUID whenever the groom fitting logic changes in a way that invalidates cached results.
	static const FGuid GroomFittingDDCVersion(0x36DB27C7, 0xAF94429A, 0x8B1B28C0, 0x2ECD956F);

	static UE::DerivedData::FCacheKey MakeGroomFittingCacheKey(
		const FString& TargetMeshDerivedDataKey,
		TNotNull<const UGroomBindingAsset*> GroomBinding,
		TNotNull<const UGroomAsset*> GroomAsset,
		const FGroomCardConversionParams& ConversionParams,
		TNotNull<const UMaterialInterface*> CardsMaterial,
		const FGuid& BuildCacheGuid)
	{
		using namespace UE::DerivedData;

		FIoHashBuilder KeyHashBuilder;
		KeyHashBuilder.Update(&GroomFittingDDCVersion, sizeof(GroomFittingDDCVersion));
		KeyHashBuilder.Update(TargetMeshDerivedDataKey.GetCharArray().GetData(), TargetMeshDerivedDataKey.GetCharArray().Num() * sizeof(TCHAR));

		const FIoHash BindingHash = HashUtilities::HashUObject(GroomBinding);
		KeyHashBuilder.Update(&BindingHash, sizeof(BindingHash));

		const FIoHash GroomHash = HashUtilities::HashUObject(GroomAsset);
		KeyHashBuilder.Update(&GroomHash, sizeof(GroomHash));

		const FIoHash ParamsHash = HashUtilities::HashUStruct(FGroomCardConversionParams::StaticStruct(), &ConversionParams);
		KeyHashBuilder.Update(&ParamsHash, sizeof(ParamsHash));

		const FIoHash MaterialHash = HashUtilities::HashUObject(CardsMaterial);
		KeyHashBuilder.Update(&MaterialHash, sizeof(MaterialHash));

		KeyHashBuilder.Update(&BuildCacheGuid, sizeof(BuildCacheGuid));

		FCacheKey CacheKey;
		CacheKey.Bucket = FCacheBucket(TEXT("MetaHumanGroomFitting"));
		CacheKey.Hash = KeyHashBuilder.Finalize();
		return CacheKey;
	}

	static const UE::DerivedData::FValueId GroomMeshDescriptionsValueId = UE::DerivedData::FValueId::FromName("GroomMeshDescriptions");

	static FString MakeGroomFittingCacheRecordName(const USkeletalMesh* TargetBodyMesh)
	{
		return FString::Format(TEXT("MetaHumanCrowdGroomFitting_{0}"), { TargetBodyMesh->GetPathName() });
	}

	static void SerializeGroomMeshDescriptions(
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

	// Serializes the MeshDescriptions from a fitted groom skeletal mesh into the DDC.
	static void StoreGroomMeshDescriptionsInDDC(
		const UE::DerivedData::FCacheKey& CacheKey,
		const USkeletalMesh* GroomMesh,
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

		int32 NumLODs = GroomMesh->GetNumSourceModels();
		TArray<FMeshDescription> MeshDescriptions;
		MeshDescriptions.Reserve(NumLODs);
		for (int32 LODIndex = 0; LODIndex < NumLODs; ++LODIndex)
		{
			const FMeshDescription* MeshDesc = GroomMesh->GetMeshDescription(LODIndex);
			check(MeshDesc);
			MeshDescriptions.Emplace(*MeshDesc);
		}

		SerializeGroomMeshDescriptions(Ar, MeshDescriptions);

		FCacheRecordBuilder RecordBuilder(CacheKey);
		FValue Value = FValue::Compress(FSharedBuffer::MakeView(SerializedData.GetData(), SerializedData.Num()));
		RecordBuilder.AddValue(GroomMeshDescriptionsValueId, MoveTemp(Value));

		FRequestOwner RequestOwner(EPriority::Normal);
		FCachePutRequest PutRequest = {
			FSharedString(MakeGroomFittingCacheRecordName(TargetBodyMesh)),
			RecordBuilder.Build(),
			ECachePolicy::Default
		};
		Cache->Put(MakeArrayView(&PutRequest, 1), RequestOwner, [](FCachePutResponse&&) {});
		RequestOwner.Wait();
	}

	// Attempts to load cached MeshDescriptions from the DDC and rebuild a full USkeletalMesh
	// from them. Materials are not cached; the caller is responsible for setting them after a
	// successful load.
	static bool TryLoadGroomMeshFromDDC(
		const UE::DerivedData::FCacheKey& CacheKey,
		USkeletalMesh* GroomMesh,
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
		Request.Name = MakeGroomFittingCacheRecordName(TargetBodyMesh);
		Request.Key = CacheKey;
		Request.Policy = ECachePolicy::Default;

		FRequestOwner RequestOwner(EPriority::Blocking);
		Cache->Get(MakeArrayView(&Request, 1), RequestOwner,
			[&CachedData](FCacheGetResponse&& Response)
			{
				if (Response.Status == EStatus::Ok)
				{
					const FCompressedBuffer& CompressedBuffer = Response.Record.GetValue(GroomMeshDescriptionsValueId).GetData();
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
		SerializeGroomMeshDescriptions(Ar, MeshDescriptions);

		const int32 NumLODs = MeshDescriptions.Num();

		// Build the skeletal mesh from the cached MeshDescriptions, using the same path
		// as the cache-miss flow (ConvertMeshDescriptionsToSkeletalMesh -> InitializeSkeletalMeshFromMeshDescriptions).
		TArray<const FMeshDescription*> MeshDescriptionPtrs;
		MeshDescriptionPtrs.Reserve(NumLODs);
		for (const FMeshDescription& Desc : MeshDescriptions)
		{
			MeshDescriptionPtrs.Add(&Desc);
		}

		FStaticToSkeletalMeshConverter::FInitializationParams Params;
		Params.bRecomputeNormals = false;
		Params.bRecomputeTangents = false;

		if (!FStaticToSkeletalMeshConverter::InitializeSkeletalMeshFromMeshDescriptions(
			GroomMesh, MeshDescriptionPtrs, TargetBodyMesh->GetRefSkeleton(), Params))
		{
			return false;
		}

		GroomMesh->SetSkeleton(const_cast<USkeleton*>(TargetBodyMesh->GetSkeleton()));

		return true;
	}

	bool TryPostProcessCardSkeletalMesh(const FMetaHumanCrowdGroomBuildInput& GroomBuildInput, TNotNull<USkeletalMesh*> Mesh)
	{
		FScopedSkeletalMeshPostEditChange ScopedSkeletalMeshPostEditChange(Mesh);

		// Post-process the mesh on the cache hit path (same operations as cache miss).
		FMetaHumanCharacterEditorBuild::StripLODsFromMesh(Mesh, GroomBuildInput.GroomLODsToUse);

		if (GroomBuildInput.TargetSkeleton)
		{
			// This is unrecoverable and needs to fail the whole pipeline, because it could cause
			// asserts later.
			if (!UE::MetaHuman::CrowdEditorUtilities::TryRebindToSkeleton(Mesh, GroomBuildInput.TargetSkeleton))
			{
				return false;
			}
		}

		if (GroomBuildInput.bGenerateNaniteMeshes)
		{
			UE::MetaHuman::CrowdEditorUtilities::SafeEnableNanite(Mesh);
		}

		UE::MetaHuman::CrowdEditorUtilities::SetOptimizeForInstancing(Mesh);

		return true;
	}

	/**
	 * Assigns all vertices to a single bone with full weight.
	 *
	 * @param InOutTargetMeshDesc Mesh Description to update
	 * @param InTargetBoneName Bone to assign all vertices to
	 * @return True if successful, false otherwise
	 */
	bool AssignAllVerticesToBone(
		FMeshDescription& InOutTargetMeshDesc,
		FName InTargetBoneName)
	{
		if (InTargetBoneName.IsNone())
		{
			return false;
		}

		FSkeletalMeshAttributes TargetAttribs(InOutTargetMeshDesc);
		FSkinWeightsVertexAttributesRef TargetSW = TargetAttribs.GetVertexSkinWeights();
		FSkeletalMeshAttributes::FBoneNameAttributesConstRef BoneNames = TargetAttribs.GetBoneNames();

		if (!TargetSW.IsValid())
		{
			UE_LOGFMT(LogMetaHumanCrowdEditor, Warning, "AssignAllVerticesToBone: target MeshDescription has no skin weight attributes");
			return false;
		}

		if (!BoneNames.IsValid())
		{
			UE_LOGFMT(LogMetaHumanCrowdEditor, Warning, "AssignAllVerticesToBone: target MeshDescription has no bone name attributes");
			return false;
		}

		int32 TargetBoneID = INDEX_NONE;
		if (BoneNames.IsValid())
		{
			for (const FBoneID BoneID : TargetAttribs.Bones().GetElementIDs())
			{
				if (BoneNames.Get(BoneID) == InTargetBoneName)
				{
					TargetBoneID = BoneID.GetValue();
					break;
				}
			}
		}

		if (TargetBoneID == INDEX_NONE)
		{
			return false;
		}

		UE::AnimationCore::FBoneWeightsSettings Settings;
		Settings.SetNormalizeType(UE::AnimationCore::EBoneWeightNormalizeType::Always);
		const UE::AnimationCore::FBoneWeights FullWeight = UE::AnimationCore::FBoneWeights::Create(
			{ UE::AnimationCore::FBoneWeight(TargetBoneID, 1.0f) }, Settings);

		for (const FVertexID VID : InOutTargetMeshDesc.Vertices().GetElementIDs())
		{
			TargetSW.Set(VID, FullWeight);
		}

		return true;
	}

	/**
	 * Builds connected components from mesh triangles using union-find.
	 *
	 * @param InMeshDesc Mesh description to analyze
	 * @param OutIndexToVertexID Output array mapping compact index to FVertexID (needed because vertex IDs can be sparse)
	 * @param OutComponentIDs Output array mapping compact vertex index to component ID
	 */
	void BuildConnectedComponents(const FMeshDescription* InMeshDesc, TArray<FVertexID>& OutIndexToVertexID, TArray<int32>& OutComponentIDs)
	{
		// Build compact index mapping since vertex IDs can be sparse after deletions/reuse
		const FVertexArray& Vertices = InMeshDesc->Vertices();
		const int32 NumVertices = Vertices.Num();

		// Build both forward (for internal use) and reverse (for output) mappings
		TMap<FVertexID, int32> VertexIDToIndex;
		VertexIDToIndex.Reserve(NumVertices);
		OutIndexToVertexID.SetNumUninitialized(NumVertices);

		int32 CompactIndex = 0;
		for (const FVertexID VertexID : Vertices.GetElementIDs())
		{
			VertexIDToIndex.Add(VertexID, CompactIndex);
			OutIndexToVertexID[CompactIndex] = VertexID;
			CompactIndex++;
		}

		// Union-Find data structure
		TArray<int32> Parent;
		TArray<int32> Rank;
		Parent.SetNumUninitialized(NumVertices);
		Rank.SetNumZeroed(NumVertices);

		// Initialize: each vertex is its own parent
		for (int32 i = 0; i < NumVertices; ++i)
		{
			Parent[i] = i;
		}

		// Find with path compression
		auto Find = [&Parent](int32 x) -> int32
		{
			// Iterative path compression
			int32 Root = x;
			while (Parent[Root] != Root)
			{
				Root = Parent[Root];
			}
			// Compress path
			while (Parent[x] != Root)
			{
				int32 Next = Parent[x];
				Parent[x] = Root;
				x = Next;
			}
			return Root;
		};

		// Union by rank
		auto Unite = [&Parent, &Rank, &Find](int32 x, int32 y)
		{
			int32 RootX = Find(x);
			int32 RootY = Find(y);

			if (RootX != RootY)
			{
				if (Rank[RootX] < Rank[RootY])
				{
					Parent[RootX] = RootY;
				}
				else if (Rank[RootX] > Rank[RootY])
				{
					Parent[RootY] = RootX;
				}
				else
				{
					Parent[RootY] = RootX;
					Rank[RootX]++;
				}
			}
		};

		// Unite vertices that share triangle edges
		for (const FTriangleID TriangleID : InMeshDesc->Triangles().GetElementIDs())
		{
			TArrayView<const FVertexInstanceID> VertexInstanceIDs = InMeshDesc->GetTriangleVertexInstances(TriangleID);

			const int32 V0 = VertexIDToIndex[InMeshDesc->GetVertexInstanceVertex(VertexInstanceIDs[0])];
			const int32 V1 = VertexIDToIndex[InMeshDesc->GetVertexInstanceVertex(VertexInstanceIDs[1])];
			const int32 V2 = VertexIDToIndex[InMeshDesc->GetVertexInstanceVertex(VertexInstanceIDs[2])];

			Unite(V0, V1);
			Unite(V1, V2);
			Unite(V2, V0);
		}

		// Normalize component IDs to be contiguous (0, 1, 2, ...)
		TMap<int32, int32> RootToComponentID;
		OutComponentIDs.SetNumUninitialized(NumVertices);

		int32 NextComponentID = 0;
		for (int32 i = 0; i < NumVertices; ++i)
		{
			const int32 Root = Find(i);

			if (int32* ExistingID = RootToComponentID.Find(Root))
			{
				OutComponentIDs[i] = *ExistingID;
			}
			else
			{
				RootToComponentID.Add(Root, NextComponentID);
				OutComponentIDs[i] = NextComponentID;
				NextComponentID++;
			}
		}
	}

	/**
	 * Copies skin weights using strand-based approach.
	 * Identifies strands via connected components, finds anchor point (closest to source mesh),
	 * and applies uniform weights to all vertices in each strand.
	 *
	 * When InParams.TargetBoneName is specified, only source triangles influenced by that bone
	 * or its descendants are considered for anchor matching. This prevents long hair strands
	 * from picking up weights from shoulder/spine bones when their tips hang near the body.
	 *
	 * @param InSourceSkelMesh Source skeletal mesh to copy weights from (e.g., face)
	 * @param InOutTargetMeshDesc Mesh Description to update
	 * @param InParams Parameters controlling weight transfer
	 * @return True if successful, false otherwise
	 */
	bool CopySkinWeightsStrandBased(
		TNotNull<const USkeletalMesh*> InSourceSkelMesh,
		FMeshDescription& InOutTargetMeshDesc,
		const FGroomCardConversionParams& InParams)
	{
		const FMeshDescription* SourceMeshDesc = InSourceSkelMesh->GetMeshDescription(0);

		if (!SourceMeshDesc)
		{
			return false;
		}

		FSkeletalMeshConstAttributes SourceMeshAttribs(*SourceMeshDesc);
		FSkinWeightsVertexAttributesConstRef SourceSkinWeights = SourceMeshAttribs.GetVertexSkinWeights();
		const FReferenceSkeleton& RefSkeleton = InSourceSkelMesh->GetRefSkeleton();

		if (!SourceSkinWeights.IsValid())
		{
			UE_LOGFMT(LogMetaHumanCrowdEditor, Warning, "CopySkinWeightsStrandBased: source mesh has no skin weight attributes");
			return false;
		}

		// Build set of excluded polygon group IDs based on material slot names
		TSet<FPolygonGroupID> ExcludedPolygonGroups;
		TPolygonGroupAttributesConstRef<FName> PolygonGroupMaterialSlotNames = SourceMeshAttribs.GetPolygonGroupMaterialSlotNames();

		for (const FPolygonGroupID PolygonGroupID : SourceMeshDesc->PolygonGroups().GetElementIDs())
		{
			const FName SlotName = PolygonGroupMaterialSlotNames[PolygonGroupID];
			if (InParams.ExcludedMaterialSlotNames.Contains(SlotName))
			{
				ExcludedPolygonGroups.Add(PolygonGroupID);
			}
		}

		// Build set of valid bone indices (target bone and all its descendants)
		// When specified, only source triangles influenced by these bones are considered
		TSet<int32> ValidBoneIndices;
		if (!InParams.TargetBoneName.IsNone())
		{
			const int32 TargetBoneIndex = RefSkeleton.FindBoneIndex(InParams.TargetBoneName);
			if (TargetBoneIndex != INDEX_NONE)
			{
				ValidBoneIndices.Add(TargetBoneIndex);

				// Add all descendant bones
				for (int32 BoneIndex = 0; BoneIndex < RefSkeleton.GetNum(); ++BoneIndex)
				{
					int32 ParentIndex = RefSkeleton.GetParentIndex(BoneIndex);
					while (ParentIndex != INDEX_NONE)
					{
						if (ParentIndex == TargetBoneIndex)
						{
							ValidBoneIndices.Add(BoneIndex);
							break;
						}
						ParentIndex = RefSkeleton.GetParentIndex(ParentIndex);
					}
				}
			}
		}

		// Helper to check if vertex has significant weight from valid bones
		auto HasValidBoneInfluence = [&SourceSkinWeights, &ValidBoneIndices, &InParams](int32 VertexIndex) -> bool
		{
			if (ValidBoneIndices.IsEmpty())
			{
				return true; // No filter, accept all triangles
			}

			for (UE::AnimationCore::FBoneWeight BoneWeight : SourceSkinWeights.Get(FVertexID(VertexIndex)))
			{
				if (BoneWeight.GetWeight() > InParams.BlendWeightsThreshold &&
					ValidBoneIndices.Contains(BoneWeight.GetBoneIndex()))
				{
					return true;
				}
			}
			return false;
		};

		// Build list of triangles with vertex positions
		struct FSourceTriangle
		{
			FVector P0, P1, P2;
			int32 V0, V1, V2;
		};

		TArray<FSourceTriangle> SourceTriangles;

		for (const FTriangleID TriangleID : SourceMeshDesc->Triangles().GetElementIDs())
		{
			// Skip triangles belonging to excluded material slots
			if (ExcludedPolygonGroups.Contains(SourceMeshDesc->GetTrianglePolygonGroup(TriangleID)))
			{
				continue;
			}

			TArrayView<const FVertexInstanceID> VertexInstanceIDs = SourceMeshDesc->GetTriangleVertexInstances(TriangleID);

			const FVertexID V0 = SourceMeshDesc->GetVertexInstanceVertex(VertexInstanceIDs[0]);
			const FVertexID V1 = SourceMeshDesc->GetVertexInstanceVertex(VertexInstanceIDs[1]);
			const FVertexID V2 = SourceMeshDesc->GetVertexInstanceVertex(VertexInstanceIDs[2]);

			// Skip triangles without valid bone influence (when target bone filter is active)
			if (!HasValidBoneInfluence(V0.GetValue()) &&
				!HasValidBoneInfluence(V1.GetValue()) &&
				!HasValidBoneInfluence(V2.GetValue()))
			{
				continue;
			}

			SourceTriangles.Add({
				FVector(SourceMeshDesc->GetVertexPosition(V0)),
				FVector(SourceMeshDesc->GetVertexPosition(V1)),
				FVector(SourceMeshDesc->GetVertexPosition(V2)),
				V0.GetValue(),
				V1.GetValue(),
				V2.GetValue()
			});
		}

		if (SourceTriangles.IsEmpty())
		{
			return false;
		}

		// Helper to read weights for a source vertex
		auto GetSourceVertexWeights = [&SourceSkinWeights, &RefSkeleton](int32 VertexIndex) -> TMap<FName, float>
		{
			TMap<FName, float> Weights;
			for (UE::AnimationCore::FBoneWeight BoneWeight : SourceSkinWeights.Get(FVertexID(VertexIndex)))
			{
				const FName BoneName = RefSkeleton.GetBoneName(BoneWeight.GetBoneIndex());
				Weights.Add(BoneName, BoneWeight.GetWeight());
			}
			return Weights;
		};

		// Build connected components (strands) and get vertex ID mapping
		// This must happen first since we need the mapping for parallel vertex processing
		TArray<FVertexID> IndexToVertexID;
		TArray<int32> ComponentIDs;
		BuildConnectedComponents(&InOutTargetMeshDesc, IndexToVertexID, ComponentIDs);

		const int32 TargetNumVertices = IndexToVertexID.Num();
		if (TargetNumVertices == 0)
		{
			return false;
		}

		// Store results for thread-safe parallel computation
		struct FVertexClosestInfo
		{
			float DistSq;
			int32 TriangleIndex;
			FVector BarycentricCoords;
		};
		TArray<FVertexClosestInfo> VertexClosestInfo;
		VertexClosestInfo.SetNum(TargetNumVertices);

		// Parallel search for closest triangles (using compact indices)
		ParallelFor(TargetNumVertices, [&](int32 CompactIndex)
		{
			const FVector VertexPos = FVector(InOutTargetMeshDesc.GetVertexPosition(IndexToVertexID[CompactIndex]));

			float MinDistSq = TNumericLimits<float>::Max();
			int32 ClosestTriIdx = 0;
			FVector ClosestBary = FVector(1.0f, 0.0f, 0.0f);

			for (int32 TriIdx = 0; TriIdx < SourceTriangles.Num(); ++TriIdx)
			{
				const FSourceTriangle& Tri = SourceTriangles[TriIdx];
				const FVector ClosestPoint = FMath::ClosestPointOnTriangleToPoint(VertexPos, Tri.P0, Tri.P1, Tri.P2);
				const float DistSq = FVector::DistSquared(VertexPos, ClosestPoint);

				if (DistSq < MinDistSq)
				{
					MinDistSq = DistSq;
					ClosestTriIdx = TriIdx;
					ClosestBary = FMath::GetBaryCentric2D(ClosestPoint, Tri.P0, Tri.P1, Tri.P2);
				}
			}

			VertexClosestInfo[CompactIndex] = { MinDistSq, ClosestTriIdx, ClosestBary };
		});

		int32 NumComponents = 0;
		for (int32 CompID : ComponentIDs)
		{
			NumComponents = FMath::Max(NumComponents, CompID + 1);
		}

		TArray<TArray<int32>> ComponentVertices;
		ComponentVertices.SetNum(NumComponents);
		for (int32 CompactIndex = 0; CompactIndex < TargetNumVertices; ++CompactIndex)
		{
			ComponentVertices[ComponentIDs[CompactIndex]].Add(CompactIndex);
		}

		// For each strand, find anchor and compute weights (parallelized)
		struct FStrandWeights
		{
			TMap<FName, float> Weights;
		};
		TArray<FStrandWeights> StrandWeights;
		StrandWeights.SetNum(NumComponents);

		ParallelFor(NumComponents, [&](int32 ComponentIndex)
		{
			const TArray<int32>& VerticesInStrand = ComponentVertices[ComponentIndex];

			if (VerticesInStrand.IsEmpty())
			{
				return;
			}

			// Find anchor: vertex in strand with minimum distance to source mesh
			int32 AnchorVertexID = VerticesInStrand[0];
			float MinDistSq = VertexClosestInfo[AnchorVertexID].DistSq;

			for (int32 VertexID : VerticesInStrand)
			{
				if (VertexClosestInfo[VertexID].DistSq < MinDistSq)
				{
					MinDistSq = VertexClosestInfo[VertexID].DistSq;
					AnchorVertexID = VertexID;
				}
			}

			// Use anchor's precomputed closest triangle info
			const FVertexClosestInfo& AnchorInfo = VertexClosestInfo[AnchorVertexID];
			const FSourceTriangle& AnchorTri = SourceTriangles[AnchorInfo.TriangleIndex];
			const FVector& ClosestBary = AnchorInfo.BarycentricCoords;

			// Get weights from source mesh at anchor point
			const TMap<FName, float> Weights0 = GetSourceVertexWeights(AnchorTri.V0);
			const TMap<FName, float> Weights1 = GetSourceVertexWeights(AnchorTri.V1);
			const TMap<FName, float> Weights2 = GetSourceVertexWeights(AnchorTri.V2);

			// Collect all bone names
			TSet<FName> AllBones;
			for (const TPair<FName, float>& Pair : Weights0)
			{
				AllBones.Add(Pair.Key);
			}
			for (const TPair<FName, float>& Pair : Weights1)
			{
				AllBones.Add(Pair.Key);
			}
			for (const TPair<FName, float>& Pair : Weights2)
			{
				AllBones.Add(Pair.Key);
			}

			// Interpolate weights using barycentric coordinates
			TMap<FName, float>& InterpolatedWeights = StrandWeights[ComponentIndex].Weights;
			for (FName BoneName : AllBones)
			{
				const float W0 = Weights0.Contains(BoneName) ? Weights0[BoneName] : 0.0f;
				const float W1 = Weights1.Contains(BoneName) ? Weights1[BoneName] : 0.0f;
				const float W2 = Weights2.Contains(BoneName) ? Weights2[BoneName] : 0.0f;

				const float InterpolatedWeight = W0 * ClosestBary.X + W1 * ClosestBary.Y + W2 * ClosestBary.Z;

				if (InterpolatedWeight > InParams.BlendWeightsThreshold)
				{
					InterpolatedWeights.Add(BoneName, InterpolatedWeight);
				}
			}
		});

		// Write strand weights directly into the target MeshDescription.
		FSkeletalMeshAttributes TargetAttribs(InOutTargetMeshDesc);
		FSkinWeightsVertexAttributesRef TargetSW = TargetAttribs.GetVertexSkinWeights();
		FSkeletalMeshAttributes::FBoneNameAttributesConstRef TargetBoneNames = TargetAttribs.GetBoneNames();

		if (!TargetSW.IsValid())
		{
			UE_LOGFMT(LogMetaHumanCrowdEditor, Warning, "CopySkinWeightsStrandBased: target MeshDescription has no skin weight attributes");
			return false;
		}

		if (!TargetBoneNames.IsValid())
		{
			UE_LOGFMT(LogMetaHumanCrowdEditor, Warning, "CopySkinWeightsStrandBased: target MeshDescription has no bone name attributes");
			return false;
		}

		TMap<FName, int32> BoneNameToID;
		for (const FBoneID BoneID : TargetAttribs.Bones().GetElementIDs())
		{
			BoneNameToID.Add(TargetBoneNames.Get(BoneID), BoneID.GetValue());
		}

		UE::AnimationCore::FBoneWeightsSettings Settings;
		Settings.SetNormalizeType(UE::AnimationCore::EBoneWeightNormalizeType::Always);

		for (int32 CompactIndex = 0; CompactIndex < TargetNumVertices; ++CompactIndex)
		{
			const int32 ComponentIndex = ComponentIDs[CompactIndex];
			const TMap<FName, float>& Weights = StrandWeights[ComponentIndex].Weights;
			TArray<UE::AnimationCore::FBoneWeight> BWArray;

			for (const TPair<FName, float>& Pair : Weights)
			{
				if (const int32* BID = BoneNameToID.Find(Pair.Key))
				{
					BWArray.Add(UE::AnimationCore::FBoneWeight(*BID, Pair.Value));
				}
			}

			TargetSW.Set(IndexToVertexID[CompactIndex], UE::AnimationCore::FBoneWeights::Create(BWArray, Settings));
		}

		return true;
	}

	/**
	 * Copies skin weights from source skeletal mesh directly into a target MeshDescription
	 * using the method specified in InParams. Does not call CommitMeshDescription, the
	 * caller is responsible for committing.
	 *
	 * @param InSourceSkelMesh		Source skeletal mesh to copy weights from
	 * @param InOutTargetMeshDesc	Target MeshDescription to write weights into
	 * @param InParams				Parameters controlling the weight transfer
	 * @return						True if successful, false otherwise
	 */
	bool CopySkinWeights(
		TNotNull<const USkeletalMesh*> InSourceSkelMesh,
		FMeshDescription& InOutTargetMeshDesc,
		const FGroomCardConversionParams& InParams)
	{
		switch (InParams.SkinWeightMethod)
		{
		case EMetaHumanCrowdGroomSkinWeightCopyMethod::None:
			return true;
		case EMetaHumanCrowdGroomSkinWeightCopyMethod::SingleBone:
			return AssignAllVerticesToBone(InOutTargetMeshDesc, InParams.TargetBoneName);
		case EMetaHumanCrowdGroomSkinWeightCopyMethod::StrandBased:
		default:
			return CopySkinWeightsStrandBased(InSourceSkelMesh, InOutTargetMeshDesc, InParams);
		}
	}

	/**
	 * Merges mesh descriptions from multiple static meshes into a single mesh description.
	 * Used to combine card meshes belonging to the same LOD level.
	 * Works directly with mesh descriptions to avoid building static mesh render data.
	 *
	 * @param InStaticMeshes Array of static meshes whose mesh descriptions will be merged
	 * @param InOutMaterials Output array of skeletal materials. New materials from the source meshes
	 *        are added only if they don't already exist (matched by MaterialSlotName).
	 * @return Merged mesh description, or nullptr if merge fails
	 */
	TUniquePtr<FMeshDescription> MergeMeshDescriptions(
		const TArray<UStaticMesh*>& InStaticMeshes,
		TArray<FSkeletalMaterial>& InOutMaterials)
	{
		if (InStaticMeshes.IsEmpty())
		{
			return nullptr;
		}

		// Collect source mesh descriptions
		TArray<const FMeshDescription*> SourceMeshDescs;
		for (UStaticMesh* StaticMesh : InStaticMeshes)
		{
			if (const FMeshDescription* MeshDesc = StaticMesh->GetMeshDescription(0))
			{
				SourceMeshDescs.Add(MeshDesc);
			}
		}

		if (SourceMeshDescs.IsEmpty())
		{
			return nullptr;
		}

		// Build a set of existing material slot names for fast lookup
		TSet<FName> ExistingSlotNames;
		for (const FSkeletalMaterial& ExistingMaterial : InOutMaterials)
		{
			ExistingSlotNames.Add(ExistingMaterial.MaterialSlotName);
		}

		// Add materials from first mesh, skipping any that already exist
		if (InStaticMeshes[0])
		{
			for (const FStaticMaterial& StaticMaterial : InStaticMeshes[0]->GetStaticMaterials())
			{
				if (!ExistingSlotNames.Contains(StaticMaterial.MaterialSlotName))
				{
					FSkeletalMaterial& SkelMaterial = InOutMaterials.AddDefaulted_GetRef();
					SkelMaterial.MaterialInterface = StaticMaterial.MaterialInterface;
					SkelMaterial.MaterialSlotName = StaticMaterial.MaterialSlotName;
					SkelMaterial.ImportedMaterialSlotName = StaticMaterial.ImportedMaterialSlotName;
					SkelMaterial.UVChannelData = StaticMaterial.UVChannelData;

					ExistingSlotNames.Add(StaticMaterial.MaterialSlotName);
				}
			}
		}

		// Single mesh - clone its description directly
		if (SourceMeshDescs.Num() == 1)
		{
			return MakeUnique<FMeshDescription>(*SourceMeshDescs[0]);
		}

		// Merge multiple mesh descriptions
		TUniquePtr<FMeshDescription> MergedMeshDesc = MakeUnique<FMeshDescription>();

		// Determine max UV channels from source meshes before registering attributes
		int32 MaxUVChannels = 0;
		for (const FMeshDescription* SourceMeshDesc : SourceMeshDescs)
		{
			MaxUVChannels = FMath::Max(MaxUVChannels, SourceMeshDesc->GetNumUVElementChannels());
		}

		// Set UV channels before registering attributes
		if (MaxUVChannels > 0)
		{
			MergedMeshDesc->SetNumUVChannels(MaxUVChannels);
		}

		FStaticMeshAttributes(*MergedMeshDesc).Register();

		// Merge all source meshes into the target
		FStaticMeshOperations::FAppendSettings AppendSettings;
		AppendSettings.bMergeVertexColor = true;
		for (int32 ChannelIdx = 0; ChannelIdx < FStaticMeshOperations::FAppendSettings::MAX_NUM_UV_CHANNELS; ++ChannelIdx)
		{
			AppendSettings.bMergeUVChannels[ChannelIdx] = true;
		}

		FStaticMeshOperations::AppendMeshDescriptions(SourceMeshDescs, *MergedMeshDesc, AppendSettings);

		return MergedMeshDesc;
	}

	/**
	 * Prepares a mesh description for skeletal mesh conversion by adding bone and skin weight data.
	 * Registers skeletal mesh attributes, populates bone hierarchy from the reference skeleton,
	 * and assigns rigid skin weights (all vertices bound to root bone) as a starting point.
	 * The caller is expected to overwrite skin weights afterwards via CopySkinWeights.
	 *
	 * @param InOutMeshDesc Mesh description to prepare (modified in-place)
	 * @param InReferenceSkeleton Reference skeleton providing bone hierarchy
	 */
	void PrepareMeshDescriptionForSkeletalMesh(
		FMeshDescription& InOutMeshDesc,
		const FReferenceSkeleton& InReferenceSkeleton)
	{
		FSkeletalMeshAttributes SkeletalMeshAttributes(InOutMeshDesc);
		SkeletalMeshAttributes.Register();

		// Fill bone data from reference skeleton
		const int32 NumRefBones = InReferenceSkeleton.GetRawBoneNum();

		FSkeletalMeshAttributes::FBoneArray& Bones = SkeletalMeshAttributes.Bones();
		Bones.Reset(NumRefBones);

		FSkeletalMeshAttributes::FBoneNameAttributesRef BoneNames = SkeletalMeshAttributes.GetBoneNames();
		FSkeletalMeshAttributes::FBoneParentIndexAttributesRef BoneParentIndices = SkeletalMeshAttributes.GetBoneParentIndices();
		FSkeletalMeshAttributes::FBonePoseAttributesRef BonePoses = SkeletalMeshAttributes.GetBonePoses();

		for (int32 Index = 0; Index < NumRefBones; ++Index)
		{
			const FMeshBoneInfo& BoneInfo = InReferenceSkeleton.GetRawRefBoneInfo()[Index];
			const FTransform& BoneTransform = InReferenceSkeleton.GetRawRefBonePose()[Index];

			const FBoneID BoneID = SkeletalMeshAttributes.CreateBone();

			BoneNames.Set(BoneID, BoneInfo.Name);
			BoneParentIndices.Set(BoneID, BoneInfo.ParentIndex);
			BonePoses.Set(BoneID, BoneTransform);
		}

		// Assign rigid binding to root bone (will be overwritten by CopySkinWeights)
		FSkinWeightsVertexAttributesRef SkinWeights = SkeletalMeshAttributes.GetVertexSkinWeights();
		UE::AnimationCore::FBoneWeight RootInfluence(0, 1.0f);
		UE::AnimationCore::FBoneWeights RootBinding = UE::AnimationCore::FBoneWeights::Create({RootInfluence});

		for (const FVertexID VertexID : InOutMeshDesc.Vertices().GetElementIDs())
		{
			SkinWeights.Set(VertexID, RootBinding);
		}
	}

	/**
	 * Converts multiple mesh descriptions (one per LOD) to a skeletal mesh and copies skin weights from source mesh.
	 * Works directly with mesh descriptions to avoid building static mesh render data.
	 * Empty mesh descriptions in the array are skipped, allowing sparse LOD levels.
	 *
	 * @param InMeshDescriptions Array of mesh descriptions, one per LOD (will be modified to add skeletal data)
	 * @param InMaterials Materials to apply to the skeletal mesh
	 * @param InSourceSkelMesh Source skeletal mesh for skeleton and skin weights
	 * @param InParams Parameters controlling the weight transfer
	 * @param InOutSkeletalMesh Skeletal mesh to initialize (must be freshly created and empty)
	 * @return True if conversion is successful, false otherwise
	 */
	bool TryConvertMeshDescriptionsToSkeletalMesh(
		TArray<FMeshDescription>&& InMeshDescriptions,
		TConstArrayView<FSkeletalMaterial> InMaterials,
		TNotNull<const USkeletalMesh*> InSourceSkelMesh,
		const FGroomCardConversionParams& InParams,
		TNotNull<USkeletalMesh*> InOutSkeletalMesh)
	{
		const USkeleton* Skeleton = InSourceSkelMesh->GetSkeleton();

		if (!Skeleton)
		{
			return false;
		}

		// Prepare each non-empty mesh description with bone hierarchy and real skin weights,
		// then collect pointers for the converter. Weights must be present here so they are
		// included in the MeshDescription committed by InitializeSkeletalMeshFromMeshDescriptions,
		// making them survive subsequent mesh rebuilds.
		TArray<const FMeshDescription*> MeshDescPtrs;
		for (FMeshDescription& MeshDesc : InMeshDescriptions)
		{
			if (MeshDesc.Vertices().Num() > 0)
			{
				PrepareMeshDescriptionForSkeletalMesh(MeshDesc, InSourceSkelMesh->GetRefSkeleton());

				if (!CopySkinWeights(InSourceSkelMesh, MeshDesc, InParams))
				{
					UE_LOGFMT(LogMetaHumanCrowdEditor, Error, "TryConvertMeshDescriptionsToSkeletalMesh: failed to transfer skin weights");
					return false;
				}

				MeshDescPtrs.Add(&MeshDesc);
			}
		}

		if (MeshDescPtrs.IsEmpty())
		{
			return false;
		}

		FStaticToSkeletalMeshConverter::FInitializationParams InitParams;
		InitParams.Materials = InMaterials;

		if (!FStaticToSkeletalMeshConverter::InitializeSkeletalMeshFromMeshDescriptions(
			InOutSkeletalMesh,
			MeshDescPtrs,
			InSourceSkelMesh->GetRefSkeleton(),
			InitParams
		))
		{
			return false;
		}

		// Const cast needed here because SetSkeleton requires a non-const Skeleton.
		//
		// The Skeleton will not be modified.
		InOutSkeletalMesh->SetSkeleton(const_cast<USkeleton*>(Skeleton));

		return true;
	}

	/**
	 * Creates material instances for hair card materials.
	 * Applies groom card textures to the parent material's parameters and replaces
	 * the MaterialInterface on each entry in the materials array.
	 *
	 * @param InCardDesc Card source description containing the groom textures
	 * @param InParentMaterial Parent material to create instances from
	 * @param InOuter Outer object for the created material instances
	 * @param InOutMaterials Materials array to update in-place
	 *
	 * @note Currently only supports compact layouts (Layout2, Layout3).
	 *       Layout0/Layout1 with separate textures are not supported.
	 */
	void CreateCardMaterialInstances(
		const FHairGroupsCardsSourceDescription& InCardDesc,
		TNotNull<UMaterialInterface*> InParentMaterial,
		UObject* InOuter,
		TArray<FSkeletalMaterial>& InOutMaterials)
	{
		if (!InCardDesc.GetMesh())
		{
			return;
		}

		const FHairGroupCardsTextures& CardTextures = InCardDesc.Textures;

		// Compact layouts require at least 2 textures
		if (CardTextures.Textures.Num() < 2)
		{
			return;
		}

		// For compact layouts:
		// Index 0: TangentCoordU
		// Index 1: CoverageDepthSeed (Layout2) or ColorXYDepthGroupID (Layout3)
		UTexture2D* TangentCoordUTexture = CardTextures.Textures[0];
		UTexture2D* SecondaryTexture = CardTextures.Textures[1];

		for (FSkeletalMaterial& Material : InOutMaterials)
		{
			UMaterialInstanceConstant* MaterialInstance = NewObject<UMaterialInstanceConstant>(InOuter);
			if (MaterialInstance)
			{
				MaterialInstance->SetParentEditorOnly(InParentMaterial);
				MaterialInstance->SetTextureParameterValueEditorOnly(FName("Tangent-CoordU"), TangentCoordUTexture);
				MaterialInstance->SetTextureParameterValueEditorOnly(FName("Coverage-Depth-Seed"), SecondaryTexture);
			}

			Material.MaterialInterface = MaterialInstance;
		}
	}
}

UMetaHumanCrowdGroomEditorPipeline::UMetaHumanCrowdGroomEditorPipeline()
{
	Specification = CreateDefaultSubobject<UMetaHumanCharacterEditorPipelineSpecification>("Specification");
	Specification->BuildInputStruct = FMetaHumanCrowdGroomBuildInput::StaticStruct();

	CardsMaterial = TSoftObjectPtr<UMaterialInterface>(FSoftObjectPath(TEXT("/" UE_PLUGIN_NAME "/Materials/MI_Hair_Instanced.MI_Hair_Instanced")));
	CardConversionParams.TargetBoneName = FName("head");
	CardConversionParams.ExcludedMaterialSlotNames = { FName("eyelashes_shader_shader") };
}

UE::Tasks::TTask<FMetaHumanPaletteBuiltData> UMetaHumanCrowdGroomEditorPipeline::BuildItem(const FBuildItemParams& Params) const
{
	const UMetaHumanCrowdGroomPipeline* RuntimePipeline = Cast<UMetaHumanCrowdGroomPipeline>(GetRuntimePipeline());

	if (!RuntimePipeline)
	{
		UE_LOGFMT(LogMetaHumanCrowdEditor, Error, "Runtime pipeline for item {ItemPath} must be a UMetaHumanCrowdGroomPipeline", Params.ItemPath.ToDebugString());

		return UE::Tasks::MakeCompletedTask<FMetaHumanPaletteBuiltData>();
	}

	if (!Params.BuildInput.GetPtr<FMetaHumanCrowdGroomBuildInput>())
	{
		UE_LOGFMT(LogMetaHumanCrowdEditor, Error, "Build input not provided to Crowd Groom pipeline during build");

		return UE::Tasks::MakeCompletedTask<FMetaHumanPaletteBuiltData>();
	}

	const UObject* LoadedAsset = Params.WardrobeItem->PrincipalAsset.LoadSynchronous();
	const UGroomBindingAsset* GroomBinding = Cast<UGroomBindingAsset>(LoadedAsset);
	if (!GroomBinding)
	{
		UE_LOGFMT(LogMetaHumanCrowdEditor, Error, "Crowd Groom pipeline failed to load Groom {Groom} during build", Params.WardrobeItem->PrincipalAsset.ToString());

		return UE::Tasks::MakeCompletedTask<FMetaHumanPaletteBuiltData>();
	}

	if (!GroomBinding->GetGroom())
	{
		UE_LOGFMT(LogMetaHumanCrowdEditor, Error, "Crowd Groom pipeline failed to load Groom {Groom} during build, missing groom asset", Params.WardrobeItem->PrincipalAsset.ToString());

		return UE::Tasks::MakeCompletedTask<FMetaHumanPaletteBuiltData>();
	}

	UMaterialInterface* LoadedCardsMaterial = CardsMaterial.LoadSynchronous();
	if (!LoadedCardsMaterial)
	{
		UE_LOGFMT(LogMetaHumanCrowdEditor, Error, "Crowd Groom pipeline failed to load material {CardsMaterial} during build", CardsMaterial.ToString());

		return UE::Tasks::MakeCompletedTask<FMetaHumanPaletteBuiltData>();
	}

	const FMetaHumanCrowdGroomBuildInput& GroomBuildInput = Params.BuildInput.Get<FMetaHumanCrowdGroomBuildInput>();

	FMetaHumanPaletteBuiltData BuiltDataResult;
	FMetaHumanPipelineBuiltData& GroomBuiltData = BuiltDataResult.ItemBuiltData.Edit().Add(Params.ItemPath);
	GroomBuiltData.DefaultUnpackSubfolder = FString::Format(TEXT("Grooms/{0}"), { LoadedAsset->GetName() });

	FMetaHumanCrowdGroomBuildOutput& GroomBuildOutput = GroomBuiltData.BuildOutput.InitializeAs<FMetaHumanCrowdGroomBuildOutput>();

	const ITargetPlatform* TargetPlatform = GetTargetPlatformManager()->GetRunningTargetPlatform();

	struct FGroomFitJob
	{
		FMetaHumanPaletteItemKey TargetItemKey;
		USkeletalMesh* TargetMesh = nullptr;
		UGroomBindingAsset* NewGroomBinding = nullptr;
		UGroomAsset* NewGroom = nullptr;
	};

	TArray<FGroomFitJob> GroomFitJobs;

	for (const TPair<FMetaHumanPaletteItemKey, FMetaHumanCrowdGroomFitTarget>& FitPair : GroomBuildInput.FitTargets)
	{
		if (!FitPair.Value.OptionalCharacter.IsNull() 
			&& CompatibleHeads.Num() > 0 
			&& !CompatibleHeads.Contains(FitPair.Value.OptionalCharacter))
		{
			continue;
		}

		const FString TargetMeshDerivedDataKey = FitPair.Value.TargetMesh->GetDerivedDataKey();
		const UE::DerivedData::FCacheKey CacheKey = UE::MetaHuman::Private::MakeGroomFittingCacheKey(
			TargetMeshDerivedDataKey, GroomBinding, GroomBinding->GetGroom(), CardConversionParams, LoadedCardsMaterial, Params.BuildCacheGuid);

		{
			USkeletalMesh* CardSkelMesh = NewObject<USkeletalMesh>(Params.OuterForGeneratedObjects);
			FScopedSkeletalMeshPostEditChange ScopedSkeletalMeshPostEditChange(CardSkelMesh);

			if (UE::MetaHuman::Private::TryLoadGroomMeshFromDDC(CacheKey, CardSkelMesh, FitPair.Value.TargetMesh))
			{
				// Reconstitute materials from the source groom's card textures, since this setup 
				// isn't stored in the DDC.
				{
					const TArray<FHairGroupsCardsSourceDescription>& SourceCardsArray = GroomBinding->GetGroom()->GetHairGroupsCards();

					TArray<FSkeletalMaterial> ReconstitutedMaterials(CardSkelMesh->GetMaterials());
					for (const FHairGroupsCardsSourceDescription& CardDesc : SourceCardsArray)
					{
						if (CardDesc.GetMesh())
						{
							UE::MetaHuman::Private::CreateCardMaterialInstances(CardDesc, LoadedCardsMaterial, Params.OuterForGeneratedObjects, ReconstitutedMaterials);
							break;
						}
					}

					CardSkelMesh->SetMaterials(ReconstitutedMaterials);
				}

				if (!UE::MetaHuman::Private::TryPostProcessCardSkeletalMesh(GroomBuildInput, CardSkelMesh))
				{
					return UE::Tasks::MakeCompletedTask<FMetaHumanPaletteBuiltData>();
				}

				// Store materials in metadata
				int32 MaterialIndex = 0;
				for (const FSkeletalMaterial& Material : CardSkelMesh->GetMaterials())
				{
					if (Material.MaterialInterface)
					{
						GroomBuiltData.Metadata.Emplace(
							Material.MaterialInterface, 
							GroomBuiltData.DefaultUnpackSubfolder, 
							FString::Format(TEXT("MI_Groom_{0}_{1}"), { FitPair.Value.TargetMesh->GetName(), MaterialIndex }));
				
						MaterialIndex++;
					}
				}

				GroomBuildOutput.ItemToGroomData.Emplace(FitPair.Key, CardSkelMesh);
				GroomBuiltData.Metadata.Emplace(CardSkelMesh, GroomBuiltData.DefaultUnpackSubfolder, FString::Format(TEXT("SKM_Groom_{0}"), { FitPair.Value.TargetMesh->GetName() }));

				UE::MetaHuman::MaterialUtils::GenerateAssemblyParameters(
					{},
					RuntimePipeline->RuntimeMaterialParameters,
					CardSkelMesh->GetMaterials().Num(),
					UE::MetaHuman::MaterialUtils::MakeFetchSlotNameDelegate(CardSkelMesh->GetMaterials()),
					UE::MetaHuman::MaterialUtils::MakeFetchSlotMaterialDelegate(CardSkelMesh->GetMaterials()),
					GroomBuiltData.AssemblyParameters);

				// The fitted groom mesh was fetched from the DDC, so this iteration is done.
				continue;
			}
		}

		// DDC miss: set up for RBF fitting

		UGroomBindingAsset* NewGroomBinding = DuplicateObject<UGroomBindingAsset>(GroomBinding, GetTransientPackage());
		NewGroomBinding->ClearFlags(RF_Public | RF_Standalone);

		NewGroomBinding->SetTargetSkeletalMesh(FitPair.Value.TargetMesh);

		// This asset is only used for RBF deformer, it is not meant to be saved.
		UGroomAsset* NewGroom = DuplicateObject<UGroomAsset>(GroomBinding->GetGroom(), GetTransientPackage());

		// Bake RBF transforms. This needs to happen before decimation to match the mesh vertices
			
		// The RBF deformer doesn't support decimation in the interpolation data
		// (decimation in FHairLODSettings doesn't affect it), so we need to remove any
		// decimation first and then restore it afterwards.
		TArray<FHairGroupsInterpolation>& NewGroomInterpolationData = NewGroom->GetHairGroupsInterpolation();

		bool bSourceGroomHasDecimation = false;
		for (FHairGroupsInterpolation& Interpolation : NewGroomInterpolationData)
		{
			if (Interpolation.DecimationSettings.CurveDecimation < 1.0f
				|| Interpolation.DecimationSettings.VertexDecimation < 1.0f)
			{
				Interpolation.DecimationSettings.CurveDecimation = 1.0f;
				Interpolation.DecimationSettings.VertexDecimation = 1.0f;
				bSourceGroomHasDecimation = true;
			}
		}

		{
			// Duplicate card static meshes so they can be deformed by RBF
			// These are transient - only the final skeletal meshes are stored
			TArray<FHairGroupsCardsSourceDescription>& CardsArray = NewGroom->GetHairGroupsCards();
			for (FHairGroupsCardsSourceDescription& CardDesc : CardsArray)
			{
				if (UStaticMesh* OriginalCardMesh = CardDesc.GetMesh())
				{
					UStaticMesh* DuplicatedCardMesh = DuplicateObject<UStaticMesh>(
						OriginalCardMesh,
						GetTransientPackage());

					// Assign the duplicated mesh back to the card description
					CardDesc.ImportedMesh = DuplicatedCardMesh;

					// Make sure any async compilation is finished and the static mesh code is 
					// expecting us to to modify the meshes.
					DuplicatedCardMesh->ConditionalPostLoad();
					DuplicatedCardMesh->PreEditChange(nullptr);
				}
			}
		}

		// Clear helmets to avoid marking original assets dirty
		NewGroom->GetHairGroupsMeshes().Empty();

		if (bSourceGroomHasDecimation)
		{
			// GetRBFDeformedGroomAsset expects the binding to be set to the source
			// groom, so this is set here instead of passing NewGroom directly into
			// GetRBFDeformedGroomAsset.
			NewGroomBinding->SetGroom(NewGroom);

			// NewGroom will be used as the source groom, so we need to fire a post
			// edit change event to rebuild the derived data without decimation.
			FPropertyChangedEvent Event(FHairDecimationSettings::StaticStruct()->FindPropertyByName(GET_MEMBER_NAME_CHECKED(FHairDecimationSettings, CurveDecimation)));
			NewGroom->PostEditChangeProperty(Event);
		}

		// Null pointers are allowed here, so this will work even if there is no source mesh
		FAssetCompilingManager::Get().FinishCompilationForObjects({ NewGroomBinding->GetSourceSkeletalMesh(), NewGroomBinding->GetTargetSkeletalMesh() });

		FGroomFitJob& Job = GroomFitJobs.AddDefaulted_GetRef();
		Job.TargetItemKey = FitPair.Key;
		Job.TargetMesh = FitPair.Value.TargetMesh;
		Job.NewGroomBinding = NewGroomBinding;
		Job.NewGroom = NewGroom;
	}

	ParallelFor(TEXT("MetaHuman Crowd Groom Fitting"), GroomFitJobs.Num(), 1, 
		[&GroomFitJobs, TargetPlatform, &Params](int32 JobIndex)
		{
			// Mask modulation not used atm
			FTextureSource* MaskSource = nullptr;
			float MaskScale = 0.0f;

			// Bake the RBF transformation within the groom asset
			FGroomRBFDeformer().GetRBFDeformedGroomAsset(
				GroomFitJobs[JobIndex].NewGroomBinding->GetGroom(),
				GroomFitJobs[JobIndex].NewGroomBinding,
				MaskSource,
				MaskScale,
				GroomFitJobs[JobIndex].NewGroom,
				TargetPlatform,
				/* bShouldBuildStaticMeshes */ false);
		});

	for (FGroomFitJob& Job : GroomFitJobs)
	{
		using namespace UE::MetaHuman::Private;

		const TArray<FHairGroupsCardsSourceDescription>& CardsArray = Job.NewGroom->GetHairGroupsCards();

		// Group cards by LODIndex - cards from different groom groups but same LOD get merged
		TMap<int32, TArray<int32>> LODToCardIndices;
		for (int32 CardDescIndex = 0; CardDescIndex < CardsArray.Num(); ++CardDescIndex)
		{
			if (CardsArray[CardDescIndex].GetMesh())
			{
				LODToCardIndices.FindOrAdd(CardsArray[CardDescIndex].LODIndex).Add(CardDescIndex);
			}
		}

		// Build all available card LODs into the skeletal mesh. LOD stripping to
		// GroomLODsToUse happens after the DDC store, so the cache contains all LODs
		// and changing GroomLODsToUse doesn't invalidate the fitting cache.
		TArray<int32> SortedLODIndices;
		LODToCardIndices.GetKeys(SortedLODIndices);
		SortedLODIndices.Sort();

		TArray<FMeshDescription> MergedMeshLODs;
		TArray<FSkeletalMaterial> MergedMaterials;
		MergedMeshLODs.AddDefaulted(SortedLODIndices.Num());

		// Process each LOD level
		for (int32 MeshLODIndex = 0; MeshLODIndex < MergedMeshLODs.Num(); MeshLODIndex++)
		{
			const int32 GroomLODIndex = SortedLODIndices[MeshLODIndex];

			const TArray<int32>& CardIndices = LODToCardIndices[GroomLODIndex];

			// Collect static meshes for this LOD
			TArray<UStaticMesh*> LODCardMeshes;
			for (int32 CardDescIndex : CardIndices)
			{
				LODCardMeshes.Add(CardsArray[CardDescIndex].GetMesh());
			}

			// Merge mesh descriptions directly - avoids building static mesh render data for a merged mesh
			TUniquePtr<FMeshDescription> MergedMeshDesc = MergeMeshDescriptions(LODCardMeshes, MergedMaterials);

			if (!MergedMeshDesc)
			{
				continue;
			}

			MergedMeshLODs[MeshLODIndex] = MoveTemp(*MergedMeshDesc);
		}
		
		const FString SkelMeshName = FString::Format(TEXT("SKM_{0}"), { Job.NewGroom->GetName() });

		// Create material instances from the first available card description's textures
		for (const TPair<int32, TArray<int32>>& LODPair : LODToCardIndices)
		{
			if (!LODPair.Value.IsEmpty())
			{
				CreateCardMaterialInstances(CardsArray[LODPair.Value[0]], LoadedCardsMaterial, Params.OuterForGeneratedObjects, MergedMaterials);
				break;
			}
		}

		USkeletalMesh* CardSkelMesh = NewObject<USkeletalMesh>(Params.OuterForGeneratedObjects, *SkelMeshName, RF_Public);

		{
			FScopedSkeletalMeshPostEditChange ScopedSkeletalMeshPostEditChange(CardSkelMesh);

			if (!TryConvertMeshDescriptionsToSkeletalMesh(
				MoveTemp(MergedMeshLODs), 
				MergedMaterials, 
				Job.TargetMesh, 
				CardConversionParams, 
				CardSkelMesh))
			{
				continue;
			}

			// Cache the fitted model geometry before post-processing so that changes to which 
			// LODs are selected etc on future runs don't cause a cache miss.
			const FString TargetMeshDerivedDataKey = Job.TargetMesh->GetDerivedDataKey();
			const UE::DerivedData::FCacheKey CacheKey = MakeGroomFittingCacheKey(
				TargetMeshDerivedDataKey, GroomBinding, GroomBinding->GetGroom(), CardConversionParams, LoadedCardsMaterial, Params.BuildCacheGuid);
			StoreGroomMeshDescriptionsInDDC(CacheKey, CardSkelMesh, Job.TargetMesh);
	
			if (!UE::MetaHuman::Private::TryPostProcessCardSkeletalMesh(GroomBuildInput, CardSkelMesh))
			{
				return UE::Tasks::MakeCompletedTask<FMetaHumanPaletteBuiltData>();
			}
		}

		// Store materials in metadata
		int32 MaterialIndex = 0;
		for (const FSkeletalMaterial& Material : CardSkelMesh->GetMaterials())
		{
			if (Material.MaterialInterface)
			{
				GroomBuiltData.Metadata.Emplace(
					Material.MaterialInterface, 
					GroomBuiltData.DefaultUnpackSubfolder, 
					FString::Format(TEXT("MI_Groom_{0}_{1}"), { Job.TargetMesh->GetName(), MaterialIndex }));
			
				MaterialIndex++;
			}
		}

		GroomBuildOutput.ItemToGroomData.Emplace(Job.TargetItemKey, CardSkelMesh);

		// Try to keep the asset name short by leaving the groom name out of it, since the 
		// groom name is already part of the folder path.
		GroomBuiltData.Metadata.Emplace(CardSkelMesh, GroomBuiltData.DefaultUnpackSubfolder, FString::Format(TEXT("SKM_Groom_{0}"), { Job.TargetMesh->GetName() }));

		UE::MetaHuman::MaterialUtils::GenerateAssemblyParameters(
			{},
			RuntimePipeline->RuntimeMaterialParameters,
			CardSkelMesh->GetMaterials().Num(),
			UE::MetaHuman::MaterialUtils::MakeFetchSlotNameDelegate(CardSkelMesh->GetMaterials()),
			UE::MetaHuman::MaterialUtils::MakeFetchSlotMaterialDelegate(CardSkelMesh->GetMaterials()),
			GroomBuiltData.AssemblyParameters);
	}

	return UE::Tasks::MakeCompletedTask<FMetaHumanPaletteBuiltData>(MoveTemp(BuiltDataResult));
}

TNotNull<const UMetaHumanCharacterEditorPipelineSpecification*> UMetaHumanCrowdGroomEditorPipeline::GetSpecification() const
{
	return Specification;
}
