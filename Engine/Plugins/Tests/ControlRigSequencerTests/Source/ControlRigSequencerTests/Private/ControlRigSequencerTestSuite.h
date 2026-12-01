// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "ControlRigSequencerTestHelpers.h"
#include "Misc/Optional.h"
#include "ModularTestSuite.h"
#include "MovieSceneBindingProxy.h"

#include "ControlRigSequencerTestSuite.generated.h"

class ASkeletalMeshActor;
class UControlRig;
class ULevelSequence;
class UModularTest;
class UMovieSceneControlRigParameterTrack;
class USequencerCurveEditorObject;
class USkeletalMesh;
struct FControlRigAssetStrongReference;

/** A SkeletalMeshActor bound in the suite's level sequence, and the Control Rig track on its binding once one is added. */
USTRUCT()
struct FControlRigSequencerTestActor
{
	GENERATED_BODY()

	UPROPERTY(Transient)
	TObjectPtr<ASkeletalMeshActor> Actor;

	/** The actor's skeletal mesh asset. */
	UPROPERTY(Transient)
	TObjectPtr<USkeletalMesh> SkeletalMesh;

	UPROPERTY(Transient)
	FMovieSceneBindingProxy Binding;

	UPROPERTY(Transient)
	TObjectPtr<UMovieSceneControlRigParameterTrack> ControlRigTrack;

	/** The track's rig as it was created. */
	UPROPERTY(Transient)
	TObjectPtr<UControlRig> ControlRig;
};

/**
 * Editor-world suite for Control Rig tracks in Sequencer, shared by every spec of this plugin. It owns the per-test content:
 * one content root for every asset a test creates, a level sequence open in Sequencer, up to two bound SkeletalMeshActors
 * with their Control Rig tracks, and the type new Control Rigs get. DeleteTestContent (call it in AfterEach) removes all
 * of it and restores the Control Rig asset type.
 */
UCLASS()
class UControlRigSequencerTestSuite : public UEditorTestSuite
{
	GENERATED_BODY()

public:
	/** Records which of the test content folders (UE::ControlRigSequencerTests::GetTestContentFolders) exist before the test, so DeleteTestContent keeps them. */
	virtual void OnBeforeTest(UModularTest* Test) override;
	virtual UWorld* GetTestWorld_Implementation() const override;

	/** Creates a 30 fps level sequence (frames 0-120) under a new content root. */
	void CreateLevelSequence();

	/** Opens the level sequence in Sequencer. */
	void OpenLevelSequence();

	/** Spawns a SkeletalMeshActor with the mesh at MeshPath and binds it in the level sequence as FirstActor. */
	void BindFirstActor(const TCHAR* MeshPath = UE::ControlRigSequencerTests::SkeletalCubeMeshPath);

	/** Spawns a second SkeletalMeshActor, beside the first, with the mesh at MeshPath and binds it in the level sequence (open or not) as SecondActor. */
	void BindSecondActor(const TCHAR* MeshPath = UE::ControlRigSequencerTests::SkeletalCubeMeshPath);

	/** CreateLevelSequence, BindFirstActor, then OpenLevelSequence: a level sequence open in Sequencer with one bound SkeletalMeshActor. */
	void CreateLevelSequenceWithBoundActor(const TCHAR* MeshPath = UE::ControlRigSequencerTests::SkeletalCubeMeshPath);

	/** Makes the editor create new Control Rigs as AssetType (RigVM.BlueprintIndependentAssets) until DeleteTestContent restores it. */
	void SetNewControlRigAssetType(UE::ControlRigSequencerTests::EControlRigAssetType AssetType);

	/** Creates a Control Rig in the content root, of the type new Control Rigs get (see SetNewControlRigAssetType); see UE::ControlRigSequencerTests::CreateControlRigAsset. */
	UObject* CreateControlRigAsset(const UE::ControlRigSequencerTests::FControlRigDescription& Description);

	/** Adds a normal (absolute) Control Rig track for Rig to the actor's binding, as Sequencer's Add Control Rig does, and fills in the actor's track and rig. */
	void AddControlRigTrack(FControlRigSequencerTestActor& BoundActor, const FControlRigAssetStrongReference& Rig);

	/** Asset Actions > Reload: closes Sequencer, reloads the saved level sequence package from disk and opens the reloaded sequence again. The actors' bindings, tracks and rigs are cleared. */
	void ReloadLevelSequenceFromDisk();

	/**
	 * Closes Sequencer, destroys the actors, deletes the content root with every asset in it, on disk and in the asset registry,
	 * then the test content folders above it that the tests created and that are empty, and restores the type new Control Rigs get.
	 */
	void DeleteTestContent();

	/** Turns on the level editor's Animation Mode (the Control Rig edit mode), as Shift+8 does; DeleteTestContent turns it off again if it was off. Call it before AddControlRigTrack, which turns it on too. */
	void ActivateAnimationMode();

	/**
	 * Makes the content root the editor's last-used folder for new assets (FEditorDirectories NEW_ASSET), where editor actions
	 * that create assets without asking (for example the level sequence a Control Rig dropped in the viewport gets) put them,
	 * until DeleteTestContent restores it. Call after ContentRoot is set.
	 */
	void UseContentRootForNewAssets();

	/** Opens the Curve Editor of the open sequence, as Sequencer's Curve Editor toolbar button does, with every channel of the sequence in its tree, until DeleteTestContent closes it. */
	void OpenCurveEditor();

	/** The folder for every asset the test creates (UE::ControlRigSequencerTests::MakeTestContentRoot). */
	UPROPERTY(Transient)
	FString ContentRoot;

	UPROPERTY(Transient)
	TObjectPtr<ULevelSequence> LevelSequence;

	UPROPERTY(Transient)
	FControlRigSequencerTestActor FirstActor;

	UPROPERTY(Transient)
	FControlRigSequencerTestActor SecondActor;

	UPROPERTY(Transient)
	bool bIsLevelSequenceOpen = false;

	/** The open Curve Editor of the sequence (OpenCurveEditor), as Sequencer's scripting exposes it. */
	UPROPERTY(Transient)
	TObjectPtr<USequencerCurveEditorObject> CurveEditor;

private:
	void BindSkeletalMeshActor(FControlRigSequencerTestActor& BoundActor, const TCHAR* MeshPath, const FVector& Location, const TCHAR* ActorLabel);
	void CloseLevelSequence();
	void CloseCurveEditor();

	/** Deletes, deepest first, the test content folders that did not exist before the tests, while they hold nothing on disk or in the asset registry. */
	void DeleteEmptyTestContentFolders();

	TOptional<UE::ControlRigSequencerTests::FScopedNewControlRigAssetType> NewControlRigAssetType;

	/** Set by ActivateAnimationMode when it turned Animation Mode on, so DeleteTestContent turns it off. */
	bool bDeactivateAnimationMode = false;

	/** The editor's last-used folder for new assets before UseContentRootForNewAssets, restored by DeleteTestContent. */
	TOptional<FString> PreviousNewAssetDirectory;

	/** The test content folders that existed, on disk or in the asset registry, before the test (OnBeforeTest). */
	TArray<FString> PreexistingTestContentFolders;
};
