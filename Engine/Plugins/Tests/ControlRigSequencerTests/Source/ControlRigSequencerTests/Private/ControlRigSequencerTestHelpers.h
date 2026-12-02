// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Containers/Array.h"
#include "Containers/ArrayView.h"
#include "Containers/UnrealString.h"
#include "Math/Transform.h"
#include "UObject/NameTypes.h"
#include "UObject/Object.h"

class IConsoleVariable;
class UControlRig;
class ULevelSequence;
class UMovieSceneSection;
class UMovieSceneTrack;
class USkeletalMesh;
class USkeletalMeshComponent;
struct FEulerTransform;
struct FMovieSceneBindingProxy;

/** Helpers shared by the Control Rig in Sequencer specs. Nothing here is specific to one QMetry case. */
namespace UE::ControlRigSequencerTests
{
	/** Engine mesh with two bones (Bone01, Bone02). */
	extern const TCHAR* const SkeletalCubeMeshPath;

	/** Engine-plugin (ControlRigModules) biped mesh, for rigs that need an arm chain; see GetBipedLeftArmBones. */
	extern const TCHAR* const BipedMeshPath;

	/** The left arm chain of the biped mesh, parent first: upperarm_l, lowerarm_l, hand_l. */
	TArray<FName> GetBipedLeftArmBones();

	/** The right arm chain of the biped mesh, parent first: upperarm_r, lowerarm_r, hand_r. */
	TArray<FName> GetBipedRightArmBones();

	/**
	 * The folder that holds the tests' content roots, /Game/Automation/ControlRigSequencerTests. Moving the tests to another
	 * writable mount (for example a UEFN project) only changes this value.
	 */
	extern const TCHAR* const TestContentFolder;

	/** Returns a new, unique content folder for one test, <TestContentFolder>/<guid>. Every asset a test creates goes under it. */
	FString MakeTestContentRoot();

	/**
	 * TestContentFolder and the folders above it, deepest first, up to but not including the mount root:
	 * /Game/Automation/ControlRigSequencerTests, /Game/Automation. Saving into a content root creates any of them that is missing.
	 */
	TArray<FString> GetTestContentFolders();

	/** The two asset types a new Control Rig can have. */
	enum class EControlRigAssetType : uint8
	{
		/** Control Rig Runtime asset (no Blueprint), the default for new rigs since 5.8. */
		RuntimeAsset,
		/** Control Rig Blueprint, which the editor only creates while RigVM.BlueprintIndependentAssets is false. */
		Blueprint,
	};

	/** "Control Rig Runtime asset" or "Control Rig Blueprint", for test names and messages. */
	const TCHAR* LexToString(EControlRigAssetType AssetType);

	/** The type the editor gives a new Control Rig, read from RigVM.BlueprintIndependentAssets. */
	EControlRigAssetType GetNewControlRigAssetType();

	/** Sets RigVM.BlueprintIndependentAssets so the editor creates new Control Rigs as AssetType, and restores the previous value when destroyed. */
	class FScopedNewControlRigAssetType
	{
	public:
		explicit FScopedNewControlRigAssetType(EControlRigAssetType AssetType);
		~FScopedNewControlRigAssetType();

		FScopedNewControlRigAssetType(const FScopedNewControlRigAssetType&) = delete;
		FScopedNewControlRigAssetType& operator=(const FScopedNewControlRigAssetType&) = delete;

	private:
		IConsoleVariable* BlueprintIndependentAssetsCVar = nullptr;
		bool bPreviousBlueprintIndependentAssets = true;
	};

	/** One Euler transform animation control of a rig built by CreateControlRigAsset. */
	struct FRigControlDescription
	{
		FName Name;

		/**
		 * The bone the control drives: the Forward Solve event sets the bone's global transform to the control's, and the
		 * control starts at the bone's reference pose. NAME_None for a control at the rig root that drives nothing.
		 */
		FName DrivenBone;

		/** An earlier control of the rig to parent this one to; NAME_None parents it to the driven bone's parent bone. */
		FName ParentControl;
	};

	/** What CreateControlRigAsset builds. */
	struct FControlRigDescription
	{
		/** The asset name; the asset goes in the test content root. */
		FString AssetName;

		/** The mesh whose bones the rig imports. */
		USkeletalMesh* SkeletalMesh = nullptr;

		TArray<FRigControlDescription> Controls;

		/** Adds a Backwards Solve event, which a layered Control Rig needs. */
		bool bWithBackwardsSolve = false;
	};

	/** The name of the FK control that MakeFKChainControls makes for Bone: "<Bone><ControlNameSuffix>", by default "<Bone>_ctrl". */
	FName MakeFKControlName(FName Bone, const TCHAR* ControlNameSuffix = TEXT("_ctrl"));

	/** FK controls for a bone chain (parent first): one control per bone, named by MakeFKControlName, driving that bone, each parented to the previous one. */
	TArray<FRigControlDescription> MakeFKChainControls(TConstArrayView<FName> BoneChain, const TCHAR* ControlNameSuffix = TEXT("_ctrl"));

	/**
	 * Creates a Control Rig at AssetPath of the type GetNewControlRigAssetType() returns, with the factory the editor's create
	 * menu uses for that type, builds it as described and compiles it. Returns the Control Rig Runtime asset or the Control
	 * Rig Blueprint (FControlRigAssetStrongReference takes either), or nullptr when the asset cannot be created.
	 */
	UObject* CreateControlRigAsset(const FString& AssetPath, const FControlRigDescription& Description);

	/** The Control Rig tracks of a binding. */
	TArray<UMovieSceneTrack*> FindControlRigTracks(const FMovieSceneBindingProxy& Binding);

	/** The number of keys in all channels of a section. */
	int32 CountKeys(const UMovieSceneSection* Section);

	/** The path names of Objects (any range of object pointers), joined with ", ", for messages that show which objects a list holds. */
	template<typename ObjectRangeType>
	FString FormatPathNames(const ObjectRangeType& Objects)
	{
		TArray<FString> PathNames;
		for (const UObject* Object : Objects)
		{
			PathNames.Add(GetPathNameSafe(Object));
		}
		return FString::Join(PathNames, TEXT(", "));
	}

	/** The section ranges of a track in display frames, formatted like "[(0, 60), (60, 120)]"; an open bound is "None". */
	FString FormatSectionRanges(const UMovieSceneTrack* Track);

	/** Keys an Euler transform control (local space) at a display frame, as Sequencer does when the control is keyed. The sequence must be open in Sequencer. */
	void KeyControlEulerTransform(ULevelSequence* LevelSequence, UControlRig* ControlRig, FName ControlName, int32 DisplayFrame, const FEulerTransform& Value);

	/** The Euler transform (local space) that the sequence's channels give a control at a display frame. */
	FEulerTransform GetControlEulerTransformAtFrame(ULevelSequence* LevelSequence, UControlRig* ControlRig, FName ControlName, int32 DisplayFrame);

	/** Moves Sequencer's playhead to a display frame and evaluates the open sequence, which runs every Control Rig track's rig at that frame. */
	void EvaluateSequencerAtFrame(int32 DisplayFrame);

	/** Evaluates Sequencer at a display frame, runs the rig with the control values Sequencer set and returns a bone's global transform in the rig's hierarchy. */
	FTransform GetEvaluatedRigBoneTransform(UControlRig* ControlRig, FName BoneName, int32 DisplayFrame);

	/** Evaluates Sequencer at a display frame, updates the mesh's animation (which runs its Control Rig tracks) and returns a bone's component-space transform. */
	FTransform GetEvaluatedMeshBoneTransform(USkeletalMeshComponent* SkeletalMeshComponent, FName BoneName, int32 DisplayFrame);
}
