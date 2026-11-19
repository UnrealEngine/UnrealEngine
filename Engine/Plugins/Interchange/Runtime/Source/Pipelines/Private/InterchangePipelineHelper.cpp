// Copyright Epic Games, Inc. All Rights Reserved.

#include "InterchangePipelineHelper.h"

#include "Animation/AnimSequence.h"
#include "Animation/Skeleton.h"
#include "CoreMinimal.h"
#include "Engine/SkeletalMesh.h"
#include "Engine/SpecularProfile.h"
#include "Engine/StaticMesh.h"
#include "Engine/Texture.h"
#include "Framework/Application/SlateApplication.h"
#include "Framework/Docking/TabManager.h"
#include "GeometryCache.h"
#include "GroomAsset.h"
#include "GroomBindingAsset.h"
#include "GroomCache.h"
#include "FoliageType_InstancedStaticMesh.h"
#include "HAL/PlatformApplicationMisc.h"
#include "InterchangeAnimationTrackSetNode.h"
#include "InterchangePipelineBase.h"
#include "InterchangePipelineMeshesUtilities.h"
#include "InterchangeSceneImportAsset.h"
#include "InterchangeSceneNode.h"
#include "LevelSequence.h"
#include "LevelVariantSets.h"
#include "Materials/MaterialInterface.h"
#include "InterchangeAnimationTrackSetNode.h"
#include "InterchangeAnimSequenceFactoryNode.h"
#include "InterchangeMeshBaseNode.h"
#include "InterchangeSceneNode.h"
#include "InterchangeSkeletonFactoryNode.h"
#include "Nodes/InterchangeBaseNodeContainer.h"
#include "Nodes/InterchangeFactoryBaseNode.h"
#include "Nodes/InterchangeSourceNode.h"
#include "PhysicsEngine/PhysicsAsset.h"
#include "Sound/SoundBase.h"
#include "SparseVolumeTexture/SparseVolumeTexture.h"
#include "Widgets/SCompoundWidget.h"
#include "Widgets/SWindow.h"

namespace UE::Interchange::PipelineHelper
{
	UInterchangeAnimSequenceFactoryNode* FindAnimSequenceFactoryNodeForMesh(const UInterchangeBaseNodeContainer& NodeContainer, const FString& AnimationTrackNodeUid, const UInterchangeFactoryBaseNode* MeshFactoryNode)
	{
		const UInterchangeBaseNode* AnimationTrackNode = NodeContainer.GetNode(AnimationTrackNodeUid);
		if (!AnimationTrackNode)
		{
			return nullptr;
		}

		//The track links every AnimSequence factory node it produced, so the occurrences can be enumerated instead of named.
		TArray<UInterchangeAnimSequenceFactoryNode*> Candidates;
		{
			TArray<FString> TargetNodeUids;
			AnimationTrackNode->GetTargetNodeUids(TargetNodeUids);
			for (const FString& TargetNodeUid : TargetNodeUids)
			{
				if (UInterchangeAnimSequenceFactoryNode* Candidate = Cast<UInterchangeAnimSequenceFactoryNode>(NodeContainer.GetFactoryNode(TargetNodeUid)))
				{
					Candidates.Add(Candidate);
				}
			}
		}

		if (Candidates.IsEmpty())
		{
			return nullptr;
		}

		//A single occurrence needs no disambiguation, which also covers the tracks that never went through the
		//per-skeleton loop and so carry no SkeletonFactoryNodeUid to match on.
		if (Candidates.Num() == 1)
		{
			return Candidates[0];
		}

		//The mesh declares its skeleton as a factory dependency; that is the only place the pairing is recorded.
		FString MeshSkeletonFactoryNodeUid;
		if (MeshFactoryNode)
		{
			const TSet<FString> MeshFactoryDependencies = MeshFactoryNode->GetFactoryDependencies();
			for (const FString& DependencyUid : MeshFactoryDependencies)
			{
				if (const UInterchangeFactoryBaseNode* DependencyNode = NodeContainer.GetFactoryNode(DependencyUid))
				{
					if (DependencyNode->IsA<UInterchangeSkeletonFactoryNode>())
					{
						MeshSkeletonFactoryNodeUid = DependencyUid;
						break;
					}
				}
			}
		}

		if (MeshSkeletonFactoryNodeUid.IsEmpty())
		{
			return nullptr;
		}

		for (UInterchangeAnimSequenceFactoryNode* Candidate : Candidates)
		{
			FString CandidateSkeletonFactoryNodeUid;
			if (Candidate->GetCustomSkeletonFactoryNodeUid(CandidateSkeletonFactoryNodeUid) && CandidateSkeletonFactoryNodeUid == MeshSkeletonFactoryNodeUid)
			{
				return Candidate;
			}
		}

		return nullptr;
	}

	FAnimationAssignmentResolver::FAnimationAssignmentResolver(const UInterchangeBaseNodeContainer& InNodeContainer)
		: NodeContainer(&InNodeContainer)
	{
		InNodeContainer.IterateNodesOfType<UInterchangeSkeletalAnimationTrackNode>(
			[this](const FString& NodeUid, UInterchangeSkeletalAnimationTrackNode* TrackNode)
			{
				if (!TrackNode)
				{
					return;
				}
				const FString TrackUid = TrackNode->GetUniqueID();

				if (TrackUid.StartsWith(ConvertedFromRigidAnimationPrefixIdentifier))
				{
					//An animated static mesh promoted by bConvertStaticsWithAnimatedTransformToSkeletals. Its skeleton was
					//synthesized from the scene hierarchy, so the translated mesh node carries no skeleton dependency and
					//the skeleton map can never be keyed for it. What the track does record is the set of scene nodes it
					//animates, so index by those instead and let Resolve match on the animation.
					TMap<FString, FString> AnimatedSceneNodePayloadKeyUids;
					TMap<FString, uint8> AnimatedSceneNodePayloadKeyTypes;
					TrackNode->GetSceneNodeAnimationPayloadKeys(AnimatedSceneNodePayloadKeyUids, AnimatedSceneNodePayloadKeyTypes);

					//One converted track covers every transform track of its set, so many scene nodes share one track uid.
					//That is the intent - a single AnimSequence for the whole rigid hierarchy - and the tie-break only
					//matters if two separate track sets animate the same node.
					for (const TPair<FString, FString>& AnimatedSceneNodePayloadKeyUid : AnimatedSceneNodePayloadKeyUids)
					{
						FString& BestTrackUid = RigidAnimatedSceneNodeToTrackUid.FindOrAdd(AnimatedSceneNodePayloadKeyUid.Key);
						if (BestTrackUid.IsEmpty() || TrackUid < BestTrackUid)
						{
							BestTrackUid = TrackUid;
						}
					}
					return;
				}

				//A morph pose is assigned to its own scene node by the animation pipeline, so it arrives as an existing
				//assignment rather than as something to look up here.
				if (TrackUid.StartsWith(MorphPoseAnimationPrefixIdentifier))
				{
					return;
				}

				FString SkeletonRootUid;
				if (!TrackNode->GetCustomSkeletonNodeUid(SkeletonRootUid) || SkeletonRootUid.IsEmpty())
				{
					return;
				}

				//This is the only place a uid's prefix decides anything. Resolve works off which index a track landed
				//in, so precedence never depends on parsing a string.
				if (TrackUid.StartsWith(ScenePoseAnimationPrefixIdentifier))
				{
					//One clip per skeleton by construction, so there is nothing to tie-break.
					SkeletonToScenePoseTrackUid.Add(SkeletonRootUid, TrackUid);
					return;
				}

				FString& BestTrackUid = SkeletonToFirstAnimationTrackUid.FindOrAdd(SkeletonRootUid);
				if (BestTrackUid.IsEmpty() || TrackUid < BestTrackUid)
				{
					BestTrackUid = TrackUid;
				}
			});
	}

	FString FAnimationAssignmentResolver::Resolve(const UInterchangeSceneNode& SceneNode, const UInterchangeBaseNode& TranslatedAssetNode, bool* bOutAssigned) const
	{
		if (bOutAssigned)
		{
			*bOutAssigned = false;
		}

		FString AnimationAssetUidToPlay;
		if (!SceneNode.GetCustomAnimationAssetUidToPlay(AnimationAssetUidToPlay))
		{
			AnimationAssetUidToPlay.Reset();
		}

		//Whatever already sits on the scene node wins outright: either the translator bound it, which is not ours to
		//second-guess, or it is the morph pose the animation pipeline put there, which outranks everything below.
		if (!AnimationAssetUidToPlay.IsEmpty())
		{
			return AnimationAssetUidToPlay;
		}

		if (!NodeContainer)
		{
			//Default-constructed: nothing to assign from.
			return {};
		}

		const UInterchangeMeshBaseNode* MeshNode = Cast<UInterchangeMeshBaseNode>(&TranslatedAssetNode);
		if (!MeshNode)
		{
			return {};
		}

		const FString* TrackUidToAssign = nullptr;

		FString SkeletonDependencyUid;
		if (MeshNode->GetSkeletonDependencyUid(SkeletonDependencyUid) && !SkeletonDependencyUid.IsEmpty())
		{
			//A real animation for this skeleton, or failing that the pose the mesh was authored in.
			TrackUidToAssign = SkeletonToFirstAnimationTrackUid.Find(SkeletonDependencyUid);
			if (!TrackUidToAssign)
			{
				TrackUidToAssign = SkeletonToScenePoseTrackUid.Find(SkeletonDependencyUid);
			}
		}
		else if (!RigidAnimatedSceneNodeToTrackUid.IsEmpty())
		{
			//No skeleton on the translated mesh. Usually a plain static mesh, but it is also how an animated static mesh
			//promoted by bConvertStaticsWithAnimatedTransformToSkeletals looks: the promotion happens in the mesh
			//pipeline's instance classifier and synthesizes the skeleton from the scene hierarchy, never touching the
			//translated mesh node. There is no skeleton to key on, so match on the animation instead.
			//
			//That promotion fires when the mesh node *or any ancestor* is animated - IsImpactingMeshRecursive descends from
			//the animated node looking for the mesh - so ascend the same edge to find the track. GetParentUid and
			//GetNodeChildrenUids are two views of one edge, both written by SetNodeParentUid, so this exactly inverts it.
			//
			//Skipped entirely when no rigid-converted track exists, which is every scene import: otherwise each plain
			//static mesh would walk its whole ancestry to find nothing.
			for (FString AncestorUid = SceneNode.GetUniqueID();
				!AncestorUid.IsEmpty() && !AncestorUid.Equals(UInterchangeBaseNode::InvalidNodeUid());)
			{
				if (const FString* RigidTrackUid = RigidAnimatedSceneNodeToTrackUid.Find(AncestorUid))
				{
					TrackUidToAssign = RigidTrackUid;
					break;
				}

				const UInterchangeBaseNode* AncestorNode = NodeContainer->GetNode(AncestorUid);
				AncestorUid = AncestorNode ? AncestorNode->GetParentUid() : FString();
			}
		}

		if (!TrackUidToAssign)
		{
			//Genuinely a static mesh, or a skeleton with nothing targeting it and no pose clip of its own.
			return {};
		}

		if (bOutAssigned)
		{
			*bOutAssigned = true;
		}
		return *TrackUidToAssign;
	}

	void ShowModalDialog(TSharedRef<SInterchangeBaseConflictWidget> ConflictWidget, const FText& Title, const FVector2D& WindowSize)
	{
		TSharedPtr<SWindow> ParentWindow = FGlobalTabmanager::Get()->GetRootWindow();

		const float FbxImportWindowWidth = WindowSize.X > 150.0f ? WindowSize.X : 150.0f;
		const float FbxImportWindowHeight = WindowSize.Y > 50.0f ? WindowSize.Y : 50.0f;
		FVector2D FbxImportWindowSize = FVector2D(FbxImportWindowWidth, FbxImportWindowHeight); // Max window size it can get based on current slate

		FSlateRect WorkAreaRect = FSlateApplicationBase::Get().GetPreferredWorkArea();
		FVector2D DisplayTopLeft(WorkAreaRect.Left, WorkAreaRect.Top);
		FVector2D DisplaySize(WorkAreaRect.Right - WorkAreaRect.Left, WorkAreaRect.Bottom - WorkAreaRect.Top);

		float ScaleFactor = FPlatformApplicationMisc::GetDPIScaleFactorAtPoint(DisplayTopLeft.X, DisplayTopLeft.Y);
		FbxImportWindowSize *= ScaleFactor;

		FVector2D WindowPosition = (DisplayTopLeft + (DisplaySize - FbxImportWindowSize) / 2.0f) / ScaleFactor;

		TSharedRef<SWindow> Window = SNew(SWindow)
			.Title(Title)
			.SizingRule(ESizingRule::UserSized)
			.AutoCenter(EAutoCenter::None)
			.ClientSize(FVector2f(FbxImportWindowSize))
			.ScreenPosition(FVector2f(WindowPosition));

		ConflictWidget->SetWidgetWindow(Window);
		Window->SetContent
		(
			ConflictWidget
		);

		// @todo: we can make this slow as showing progress bar later
		FSlateApplication::Get().AddModalWindow(Window, ParentWindow, false);
	}

	bool FillSubPathFromSourceNode(UInterchangeFactoryBaseNode* FactoryNode, const UInterchangeSourceNode* SourceNode)
	{
		if (!FactoryNode || !SourceNode)
		{
			return false;
		}

		FString Prefix;
		bool bHasPrefix = SourceNode->GetCustomSubPathPrefix(Prefix);

		bool bUseAssetTypeSuffix = false;
		if (bool bAttributeValue = false; SourceNode->GetCustomUseAssetTypeSubPathSuffix(bAttributeValue))
		{
			bUseAssetTypeSuffix = bAttributeValue;
		}

		if (!bUseAssetTypeSuffix && !bHasPrefix)
		{
			// Nothing to do
			return true;
		}

		FString Suffix;
		const UClass* Class = FactoryNode->GetObjectClass();
		if (bUseAssetTypeSuffix && Class)
		{
			if (
				Class->IsChildOf(UMaterialInterface::StaticClass()) ||
				Class->IsChildOf(USpecularProfile::StaticClass())
			)
			{
				Suffix = TEXT("Materials");
			}
			else if (Class->IsChildOf(UStaticMesh::StaticClass()))
			{
				Suffix = TEXT("StaticMeshes");
			}
			else if (
				Class->IsChildOf(UTexture::StaticClass()) ||
				Class->IsChildOf(USparseVolumeTexture::StaticClass())
			)
			{
				Suffix = TEXT("Textures");
			}
			else if (
				Class->IsChildOf(USkeletalMesh::StaticClass()) ||
				Class->IsChildOf(USkeleton::StaticClass()) ||
				Class->IsChildOf(UPhysicsAsset::StaticClass()) ||
				Class->IsChildOf(UAnimSequence::StaticClass())
			)
			{
				Suffix = TEXT("SkeletalMeshes");
			}
			else if (Class->IsChildOf(ULevelSequence::StaticClass()))
			{
				Suffix = TEXT("LevelSequences");
			}
			else if (Class->IsChildOf(UGeometryCache::StaticClass()))
			{
				Suffix = TEXT("GeometryCaches");
			}
			else if (Class->IsChildOf(UGroomAsset::StaticClass()) || Class->IsChildOf(UGroomCache::StaticClass()) || Class->IsChildOf(UGroomBindingAsset::StaticClass()))
			{
				Suffix = TEXT("Grooms");
			}
			else if (Class->IsChildOf(UWorld::StaticClass()))
			{
				Suffix = TEXT("Levels");
			}
			else if (Class->IsChildOf(USoundBase::StaticClass()))
			{
				Suffix = TEXT("Sounds");
			}
			else if (Class->IsChildOf(ULevelVariantSets::StaticClass()))
			{
				Suffix = TEXT("Variants");
			}
			else if (Class->IsChildOf(UFoliageType_InstancedStaticMesh::StaticClass()))
			{
				Suffix = TEXT("Foliage");
			}
			else if (Class->IsChildOf(UInterchangeSceneImportAsset::StaticClass()))
			{
				// No suffix. Always place this outside of the asset type folders
			}
			// TODO: Category for GroomAsset, GroomCache, GroomBindingAsset.
			// Not done yet because base Interchange doesn't support those assets anyway, and it would require
			// another plugin dependency on the HairStrands plugin
			else
			{
				// Fallback to using the class name as the subfolder
				Suffix = Class->GetName();
			}
		}

		return FactoryNode->SetCustomSubPath(FPaths::Combine(Prefix, Suffix));
	}

	void GetTranslatedMeshUids(const UInterchangePipelineMeshesUtilities* PipelineMeshesUtilities, TArray<FString>& OutSkeletalMeshUids, TArray<FString>& OutStaticMeshUids, TArray<FString>& OutGeometryCacheUids)
	{
		PipelineMeshesUtilities->GetAllSkinnedMeshInstance(OutSkeletalMeshUids);
		if (OutSkeletalMeshUids.IsEmpty())
		{
			PipelineMeshesUtilities->GetAllSkinnedMeshGeometry(OutSkeletalMeshUids);
		}

		PipelineMeshesUtilities->GetAllStaticMeshInstance(OutStaticMeshUids);
		if (OutStaticMeshUids.IsEmpty())
		{
			PipelineMeshesUtilities->GetAllStaticMeshGeometry(OutStaticMeshUids);
		}

		PipelineMeshesUtilities->GetAllGeometryCacheInstance(OutGeometryCacheUids);
		if (OutGeometryCacheUids.IsEmpty())
		{
			PipelineMeshesUtilities->GetAllGeometryCacheGeometry(OutGeometryCacheUids);
		}
	}

	bool HasTranslatedAnimations(const UInterchangeBaseNodeContainer* BaseNodeContainer)
	{
		if (BaseNodeContainer->HasNodeOfType<UInterchangeAnimationTrackBaseNode>()
			|| BaseNodeContainer->HasNodeOfType<UInterchangeAnimationTrackSetNode>())
		{
			return true;
		}

		// The animation pipeline also creates an anim sequence for each mesh instance with morph target curve weights.
		bool bHasMorphTargetCurveWeights = false;
		BaseNodeContainer->BreakableIterateNodesOfType<UInterchangeSceneNode>([&bHasMorphTargetCurveWeights](const FString& NodeUid, UInterchangeSceneNode* SceneNode)
			{
				TMap<FString, float> MorphTargetCurveWeights;
				SceneNode->GetMorphTargetCurveWeights(MorphTargetCurveWeights);
				for (const TPair<FString, float>& MorphTargetCurveWeight : MorphTargetCurveWeights)
				{
					if (MorphTargetCurveWeight.Value != 0)
					{
						bHasMorphTargetCurveWeights = true;
						break;
					}
				}
				return bHasMorphTargetCurveWeights;
			});
		return bHasMorphTargetCurveWeights;
	}
}
