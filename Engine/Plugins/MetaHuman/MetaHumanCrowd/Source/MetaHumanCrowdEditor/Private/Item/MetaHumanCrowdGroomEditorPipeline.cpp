// Copyright Epic Games, Inc. All Rights Reserved.

#include "Item/MetaHumanCrowdGroomEditorPipeline.h"

#include "Item/MetaHumanCrowdGroomPipeline.h"
#include "MetaHumanCrowdEditorLog.h"
#include "MetaHumanWardrobeItem.h"

#include "Logging/StructuredLog.h"
#include "GroomBindingAsset.h"
#include "GroomAsset.h"
#include "GroomRBFDeformer.h"
#include "Interfaces/ITargetPlatform.h"
#include "Interfaces/ITargetPlatformManagerModule.h"
#include "AssetCompilingManager.h"
#include "Engine/StaticMesh.h"
#include "Engine/SkeletalMesh.h"
#include "StaticToSkeletalMeshConverter.h"
#include "SkinWeightModifier.h"
#include "ReferenceSkeleton.h"
#include "Materials/MaterialInstanceConstant.h"
#include "Engine/Texture2D.h"
#include "MeshDescription.h"
#include "StaticMeshOperations.h"
#include "StaticMeshAttributes.h"
#include "SkeletalMeshAttributes.h"
#include "Math/NumericLimits.h"
#include "Async/ParallelFor.h"

namespace UE::MetaHuman::Private
{
	/**
	 * Parameters for converting groom hair cards to skinned skeletal meshes.
	 * Controls how skin weights are transferred from a source skeletal mesh (e.g., face)
	 * to the converted card geometry.
	 */
	struct FGroomCardConversionParams
	{
		EMetaHumanCrowdGroomSkinWeightCopyMethod SkinWeightMethod = EMetaHumanCrowdGroomSkinWeightCopyMethod::StrandBased;
		float BlendWeightsThreshold = 0.002f;
		TArray<FName> ExcludedMaterialSlotNames;
		FName TargetBoneName = NAME_None;
	};

	/**
	 * Assigns all vertices to a single bone with full weight.
	 *
	 * @param InSkeletalMesh Skeletal mesh to update
	 * @param InTargetBoneName Bone to assign all vertices to
	 * @return True if successful, false otherwise
	 */
	bool AssignAllVerticesToBone(
		TNotNull<USkeletalMesh*> InSkeletalMesh,
		FName InTargetBoneName)
	{
		if (InTargetBoneName.IsNone())
		{
			return false;
		}

		const FReferenceSkeleton& RefSkeleton = InSkeletalMesh->GetRefSkeleton();

		if (RefSkeleton.FindBoneIndex(InTargetBoneName) == INDEX_NONE)
		{
			return false;
		}

		USkinWeightModifier* WeightModifier = NewObject<USkinWeightModifier>();

		if (!WeightModifier->SetSkeletalMesh(InSkeletalMesh))
		{
			return false;
		}

		const int32 NumVertices = WeightModifier->GetNumVertices();
		const TMap<FName, float> TargetWeight = { { InTargetBoneName, 1.0f } };

		for (int32 VertexID = 0; VertexID < NumVertices; ++VertexID)
		{
			WeightModifier->SetVertexWeights(VertexID, TargetWeight, true);
		}

		return WeightModifier->CommitWeightsToSkeletalMesh();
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
	 * @param InTargetSkelMesh Target skeletal mesh to apply weights to (e.g., beard cards)
	 * @param InParams Parameters controlling weight transfer
	 * @return True if successful, false otherwise
	 */
	bool CopySkinWeightsStrandBased(
		TNotNull<USkeletalMesh*> InSourceSkelMesh,
		TNotNull<USkeletalMesh*> InTargetSkelMesh,
		const FGroomCardConversionParams& InParams)
	{
		USkinWeightModifier* TargetWeightModifier = NewObject<USkinWeightModifier>();

		if (!TargetWeightModifier->SetSkeletalMesh(InTargetSkelMesh))
		{
			return false;
		}

		const FMeshDescription* SourceMeshDesc = InSourceSkelMesh->GetMeshDescription(0);
		const FMeshDescription* TargetMeshDesc = InTargetSkelMesh->GetMeshDescription(0);

		if (!SourceMeshDesc || !TargetMeshDesc)
		{
			return false;
		}

		// Get source skin weights directly from mesh description (avoids USkinWeightModifier's /Engine/ path restriction)
		FSkeletalMeshConstAttributes SourceMeshAttribs(*SourceMeshDesc);
		FSkinWeightsVertexAttributesConstRef SourceSkinWeights = SourceMeshAttribs.GetVertexSkinWeights();
		const FReferenceSkeleton& RefSkeleton = InSourceSkelMesh->GetRefSkeleton();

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

		const int32 TargetNumVertices = TargetWeightModifier->GetNumVertices();

		// Build connected components (strands) and get vertex ID mapping
		// This must happen first since we need the mapping for parallel vertex processing
		TArray<FVertexID> IndexToVertexID;
		TArray<int32> ComponentIDs;
		BuildConnectedComponents(TargetMeshDesc, IndexToVertexID, ComponentIDs);

		// Verify vertex counts match between SkinWeightModifier and MeshDescription
		if (TargetNumVertices != IndexToVertexID.Num())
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
			const FVector VertexPos = FVector(TargetMeshDesc->GetVertexPosition(IndexToVertexID[CompactIndex]));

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

		// Apply strand weights to all vertices (parallelized)
		// Note: USkinWeightModifier uses compact vertex indices internally, matching our CompactIndex
		ParallelFor(TargetNumVertices, [&](int32 CompactIndex)
		{
			const int32 ComponentIndex = ComponentIDs[CompactIndex];
			const TMap<FName, float>& Weights = StrandWeights[ComponentIndex].Weights;
			TargetWeightModifier->SetVertexWeights(CompactIndex, Weights, true);
		});

		TargetWeightModifier->NormalizeAllWeights();

		return TargetWeightModifier->CommitWeightsToSkeletalMesh();
	}

	/**
	 * Copies skin weights from source to target mesh using the specified method.
	 *
	 * @param InSourceSkelMesh Source skeletal mesh to copy weights from
	 * @param InTargetSkelMesh Target skeletal mesh to apply weights to
	 * @param InParams Parameters controlling the weight transfer
	 * @return True if successful, false otherwise
	 */
	bool CopySkinWeightsFromMesh(
		TNotNull<USkeletalMesh*> InSourceSkelMesh,
		TNotNull<USkeletalMesh*> InTargetSkelMesh,
		const FGroomCardConversionParams& InParams)
	{
		switch (InParams.SkinWeightMethod)
		{
		case EMetaHumanCrowdGroomSkinWeightCopyMethod::None:
			return true;
		case EMetaHumanCrowdGroomSkinWeightCopyMethod::SingleBone:
			return AssignAllVerticesToBone(InTargetSkelMesh, InParams.TargetBoneName);
		case EMetaHumanCrowdGroomSkinWeightCopyMethod::StrandBased:
		default:
			return CopySkinWeightsStrandBased(InSourceSkelMesh, InTargetSkelMesh, InParams);
		}
	}

	/**
	 * Merges multiple static meshes into a single static mesh.
	 * Used to combine card meshes belonging to the same LOD level.
	 * The resulting mesh is transient - only used for conversion to skeletal mesh.
	 *
	 * @param InStaticMeshes Array of static meshes to merge
	 * @param InMergedMeshName Name for the resulting merged mesh
	 * @return Merged static mesh, or nullptr if merge fails
	 */
	UStaticMesh* MergeStaticMeshes(
		const TArray<UStaticMesh*>& InStaticMeshes,
		const FString& InMergedMeshName)
	{
		if (InStaticMeshes.IsEmpty())
		{
			return nullptr;
		}

		// Single mesh - no need to merge
		if (InStaticMeshes.Num() == 1)
		{
			return InStaticMeshes[0];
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

		UStaticMesh* MergedStaticMesh = NewObject<UStaticMesh>(GetTransientPackage(), *InMergedMeshName, RF_Transient);

		// Set up source model and get the mesh description owned by the static mesh
		MergedStaticMesh->SetNumSourceModels(1);
		FMeshDescription* MergedMeshDesc = MergedStaticMesh->GetSourceModel(0).CreateMeshDescription();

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

		// Commit the mesh description to the static mesh
		MergedStaticMesh->CommitMeshDescription(0);

		// Copy materials from first mesh (cards in same LOD share same material)
		if (InStaticMeshes[0])
		{
			MergedStaticMesh->SetStaticMaterials(InStaticMeshes[0]->GetStaticMaterials());
		}

		MergedStaticMesh->Build();

		return MergedStaticMesh;
	}

	/**
	 * Converts static mesh to skeletal mesh and copies skin weights from source mesh.
	 *
	 * @param InStaticMesh Static mesh to convert
	 * @param InSourceSkelMesh Source skeletal mesh for skeleton and skin weights
	 * @param InParams Parameters controlling the weight transfer
	 * @param InOuter Outer object for the new skeletal mesh
	 * @param InName Name for the new skeletal mesh
	 * @return Skeletal mesh if conversion is successful, nullptr otherwise
	 */
	USkeletalMesh* ConvertStaticToSkeletalMesh(
		TNotNull<UStaticMesh*> InStaticMesh,
		TNotNull<USkeletalMesh*> InSourceSkelMesh,
		const FGroomCardConversionParams& InParams,
		UObject* InOuter,
		const FString& InName)
	{
		USkeleton* Skeleton = InSourceSkelMesh->GetSkeleton();

		if (!Skeleton)
		{
			return nullptr;
		}

		USkeletalMesh* NewSkeletalMesh = NewObject<USkeletalMesh>(InOuter, *InName, RF_Transient);

		const bool bConvertSuccess = FStaticToSkeletalMeshConverter::InitializeSkeletalMeshFromStaticMesh(
			NewSkeletalMesh,
			InStaticMesh,
			InSourceSkelMesh->GetRefSkeleton()
		);

		if (!bConvertSuccess)
		{
			return nullptr;
		}

		NewSkeletalMesh->SetSkeleton(Skeleton);

		// Copy skin weights from source skeletal mesh
		if (!CopySkinWeightsFromMesh(InSourceSkelMesh, NewSkeletalMesh, InParams))
		{
			UE_LOGFMT(LogMetaHumanCrowdEditor, Error, "Failed to transfer skin weights to the groom skeletal mesh");
		}

		return NewSkeletalMesh;
	}

	/**
	 * Creates material instances for a converted hair card skeletal mesh.
	 * Applies groom card textures to the parent material's parameters and assigns
	 * the resulting materials to the skeletal mesh.
	 *
	 * @param InSkelMesh Target skeletal mesh to assign materials to
	 * @param InCardDesc Card source description containing the groom textures
	 * @param InParentMaterial Parent material to create instances from.
	 *
	 * @note Currently only supports compact layouts (Layout2, Layout3).
	 *       Layout0/Layout1 with separate textures are not supported.
	 */
	void UpdateCardMaterial(
		TNotNull<USkeletalMesh*> InSkelMesh,
		const FHairGroupsCardsSourceDescription& InCardDesc,
		TNotNull<UMaterialInterface*> InParentMaterial,
		UObject* InOuter)
	{
		UStaticMesh* CardMesh = InCardDesc.GetMesh();

		if (!CardMesh)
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

		const TArray<FStaticMaterial> StaticMeshMaterials = CardMesh->GetStaticMaterials();
		const int32 MaterialsNum = StaticMeshMaterials.Num();

		TArray<FSkeletalMaterial> Materials;
		Materials.AddDefaulted(MaterialsNum);

		for (int32 i = 0; i < MaterialsNum; ++i)
		{
			FSkeletalMaterial& Material = Materials[i];

			// Create persistent UMaterialInstanceConstant for asset storage
			UMaterialInstanceConstant* MaterialInstance = NewObject<UMaterialInstanceConstant>(InOuter);
			if (MaterialInstance)
			{
				MaterialInstance->SetParentEditorOnly(InParentMaterial);
				MaterialInstance->SetTextureParameterValueEditorOnly(FName("Tangent-CoordU"), TangentCoordUTexture);
				MaterialInstance->SetTextureParameterValueEditorOnly(FName("Coverage-Depth-Seed"), SecondaryTexture);
			}

			Material.MaterialInterface = MaterialInstance;
			Material.MaterialSlotName = StaticMeshMaterials[i].MaterialSlotName;
			Material.ImportedMaterialSlotName = StaticMeshMaterials[i].ImportedMaterialSlotName;
			Material.UVChannelData = StaticMeshMaterials[i].UVChannelData;
		}

		InSkelMesh->SetMaterials(Materials);
	}
}

UMetaHumanCrowdGroomEditorPipeline::UMetaHumanCrowdGroomEditorPipeline()
{
	Specification = CreateDefaultSubobject<UMetaHumanCharacterEditorPipelineSpecification>("Specification");
	Specification->BuildInputStruct = FMetaHumanCrowdGroomBuildInput::StaticStruct();

	CardsMaterial = TSoftObjectPtr<UMaterialInterface>(FSoftObjectPath(TEXT("/MetaHumanCrowd/Materials/MI_Hair_Instanced.MI_Hair_Instanced")));
	TargetBoneName = FName("head");
	ExcludedMaterialSlotNames = { FName("eyelashes_shader_shader") };
}

UE::Tasks::TTask<FMetaHumanPaletteBuiltData> UMetaHumanCrowdGroomEditorPipeline::BuildItem(const FBuildItemParams& Params) const
{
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

	const FMetaHumanCrowdGroomBuildInput& GroomBuildInput = Params.BuildInput.Get<FMetaHumanCrowdGroomBuildInput>();

	FMetaHumanPaletteBuiltData BuiltDataResult;
	FMetaHumanPipelineBuiltData& GroomBuiltData = BuiltDataResult.ItemBuiltData.Edit().Add(Params.ItemPath);
	FMetaHumanCrowdGroomBuildOutput& GroomBuildOutput = GroomBuiltData.BuildOutput.InitializeAs<FMetaHumanCrowdGroomBuildOutput>();

	const ITargetPlatform* TargetPlatform = GetTargetPlatformManager()->GetRunningTargetPlatform();

	for (const FMetaHumanCrowdGroomMeshesToBind& BindingMesh : GroomBuildInput.BindingMeshes)
	{
		if (!BindingMesh.OptionalCharacter.IsNull() 
			&& CompatibleHeads.Num() > 0 
			&& !CompatibleHeads.Contains(BindingMesh.OptionalCharacter))
		{
			continue;
		}

		UGroomBindingAsset* CharacterBinding = DuplicateObject<UGroomBindingAsset>(GroomBinding, Params.OuterForGeneratedObjects);
		CharacterBinding->ClearFlags(RF_Public | RF_Standalone);
		GroomBuiltData.Metadata.Emplace(CharacterBinding, TEXT("Grooms"), GroomBinding->GetName());

		CharacterBinding->SetTargetSkeletalMesh(BindingMesh.MeshToBind);

		// This asset is only used for RBF deformer, it is not meant to be saved.
		UGroomAsset* NewGroom = DuplicateObject<UGroomAsset>(GroomBinding->GetGroom(), GetTransientPackage());

		// Bake RBF transforms. This needs to happen before decimation to match the mesh vertices
		{
			// The RBF deformer doesn't support decimation in the interpolation data
			// (decimation in FHairLODSettings doesn't affect it), so we need to remove any
			// decimation first and then restore it afterwards.
			TArray<FHairGroupsInterpolation>& NewGroomInterpolationData = NewGroom->GetHairGroupsInterpolation();
			const TArray<FHairGroupsInterpolation> OriginalInterpolationData = NewGroomInterpolationData;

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
				}
			}

			// Clear helmets to avoid marking original assets dirty
			NewGroom->GetHairGroupsMeshes().Empty();

			if (bSourceGroomHasDecimation)
			{
				// GetRBFDeformedGroomAsset expects the binding to be set to the source
				// groom, so this is set here instead of passing NewGroom directly into
				// GetRBFDeformedGroomAsset.
				CharacterBinding->SetGroom(NewGroom);

				// NewGroom will be used as the source groom, so we need to fire a post
				// edit change event to rebuild the derived data without decimation.
				FPropertyChangedEvent Event(FHairDecimationSettings::StaticStruct()->FindPropertyByName(GET_MEMBER_NAME_CHECKED(FHairDecimationSettings, CurveDecimation)));
				NewGroom->PostEditChangeProperty(Event);
			}

			// Ensure that groom binding skelmeshes are up to date
			if (CharacterBinding->GetSourceSkeletalMesh())
			{
				CharacterBinding->GetSourceSkeletalMesh()->Build();
			}

			if (CharacterBinding->GetTargetSkeletalMesh())
			{
				CharacterBinding->GetTargetSkeletalMesh()->Build();
			}

			// Null pointers are allowed here, so this will work even if there is no source mesh
			FAssetCompilingManager::Get().FinishCompilationForObjects({ CharacterBinding->GetSourceSkeletalMesh(), CharacterBinding->GetTargetSkeletalMesh() });

			// Mask modulation not used atm
			FTextureSource* MaskSource = nullptr;
			float MaskScale = 0.0f;

			// Bake the RBF transformation within the groom asset
			FGroomRBFDeformer().GetRBFDeformedGroomAsset(
				CharacterBinding->GetGroom(),
				CharacterBinding,
				MaskSource,
				MaskScale,
				NewGroom,
				TargetPlatform);

			// Restore original decimation settings
			if (bSourceGroomHasDecimation)
			{
				NewGroomInterpolationData = OriginalInterpolationData;

				// Apply the decimation change
				FPropertyChangedEvent Event(FHairDecimationSettings::StaticStruct()->FindPropertyByName(GET_MEMBER_NAME_CHECKED(FHairDecimationSettings, CurveDecimation)));
				NewGroom->PostEditChangeProperty(Event);
			}
		}

		// Need to call PostEditChangeProperty for the hair cards after any changes
		FPropertyChangedEvent HairGroupCardsChanged(UGroomAsset::StaticClass()->FindPropertyByName(UGroomAsset::GetHairGroupsCardsMemberName()));
		NewGroom->PostEditChangeProperty(HairGroupCardsChanged);

		// Revert the groom back
		CharacterBinding->SetGroom(GroomBinding->GetGroom());

		// Need to reset the source mesh now that the groom was baked into the target mesh
		// NOTE: we encountered issues with the UEFN cooker hanging when the source mesh was set
		CharacterBinding->SetSourceSkeletalMesh(nullptr);

		// Kick off the async binding build for preview builds
		//
		// Currently there's no reason to wait until this completes, as the
		// binding asset can still be set on a Groom Component while it's
		// building. The groom just won't appear on any actors using it until
		// the build is finished.
		CharacterBinding->Build();

		TArray<TObjectPtr<USkeletalMesh>> CardSkeletalMeshes;
		{
			using namespace UE::MetaHuman::Private;

			FGroomCardConversionParams ConversionParams;
			ConversionParams.SkinWeightMethod = EMetaHumanCrowdGroomSkinWeightCopyMethod::StrandBased;
			ConversionParams.TargetBoneName = TargetBoneName;
			ConversionParams.ExcludedMaterialSlotNames = ExcludedMaterialSlotNames;

			const TArray<FHairGroupsCardsSourceDescription>& CardsArray = NewGroom->GetHairGroupsCards();

			// Group cards by LODIndex - cards from different groom groups but same LOD get merged
			TMap<int32, TArray<int32>> LODToCardIndices;
			for (int32 CardDescIndex = 0; CardDescIndex < CardsArray.Num(); ++CardDescIndex)
			{
				if (CardsArray[CardDescIndex].GetMesh())
				{
					LODToCardIndices.FindOrAdd(CardsArray[CardDescIndex].LODIndex).Add(CardDescIndex);
				}
			}

			// Process each LOD level
			for (const TPair<int32, TArray<int32>>& LODPair : LODToCardIndices)
			{
				const int32 LODIndex = LODPair.Key;
				const TArray<int32>& CardIndices = LODPair.Value;

				// Collect static meshes for this LOD
				TArray<UStaticMesh*> LODCardMeshes;
				for (int32 CardDescIndex : CardIndices)
				{
					LODCardMeshes.Add(CardsArray[CardDescIndex].GetMesh());
				}

				// Merge meshes if multiple in LOD, otherwise use single mesh
				const FString MergedMeshName = FString::Printf(TEXT("MergedCards_LOD%d"), LODIndex);
				UStaticMesh* CardMesh = MergeStaticMeshes(LODCardMeshes, MergedMeshName);

				if (!CardMesh)
				{
					continue;
				}

				const FString SkelMeshName = FString::Format(TEXT("SKM_{0}_LOD{1}"), { NewGroom->GetName(), LODIndex });

				if (USkeletalMesh* SkelMesh = ConvertStaticToSkeletalMesh(CardMesh, BindingMesh.MeshToBind, ConversionParams, Params.OuterForGeneratedObjects, SkelMeshName))
				{
					// Rebuild to recalculate bounds
					SkelMesh->Build();

					// Use the first card description in the LOD for material setup
					if (UMaterialInterface* MaterialInstance = CardsMaterial.LoadSynchronous())
					{
						UpdateCardMaterial(SkelMesh, CardsArray[CardIndices[0]], MaterialInstance, Params.OuterForGeneratedObjects);

						// Store materials in metadata
						for (const FSkeletalMaterial& Material : SkelMesh->GetMaterials())
						{
							if (Material.MaterialInterface)
							{
								GroomBuiltData.Metadata.Emplace(Material.MaterialInterface, TEXT("Grooms"), Material.MaterialInterface->GetName());
							}
						}
					}

					CardSkeletalMeshes.Add(SkelMesh);
					GroomBuiltData.Metadata.Emplace(SkelMesh, TEXT("Grooms"), SkelMesh->GetName());
				}
			}
		}

		GroomBuildOutput.Items.Emplace(CharacterBinding, CardSkeletalMeshes);
	}

	return UE::Tasks::MakeCompletedTask<FMetaHumanPaletteBuiltData>(MoveTemp(BuiltDataResult));
}

TNotNull<const UMetaHumanCharacterEditorPipelineSpecification*> UMetaHumanCrowdGroomEditorPipeline::GetSpecification() const
{
	return Specification;
}
