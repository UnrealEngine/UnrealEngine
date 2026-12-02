// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"
#include "ModularTestSuite.h"
#include "SequencerTransientWorldTestSuite.generated.h"

class ALevelSequenceActor;
class AStaticMeshActor;
class ULevelSequence;
class UMovieScene3DTransformSection;
class UMovieScene3DTransformTrack;
enum class EUpdatePositionMethod : uint8;

/**
 * Transient game world for Sequencer specs that build a sequence in memory and play it with a ULevelSequencePlayer, plus
 * the content one test creates in it. Specs share one spec object across their Its, so everything a test builds is
 * stored here and removed by DestroyTestContent().
 */
UCLASS()
class USequencerTransientWorldTestSuite : public UTransientWorldTestSuite
{
	GENERATED_BODY()

public:
	virtual FText GetDisplayName_Implementation() const override;

	/**
	 * Spawns a movable engine cube (/Engine/BasicShapes/Cube) at the origin, so every evaluated value comes from the
	 * sequence, and a transient 30 fps level sequence from frame 0 to PlaybackEndFrame that possesses the cube.
	 */
	bool CreateLevelSequenceWithCube(const FString& CubeName, const FString& SequenceName, int32 PlaybackEndFrame);

	/** Creates a level sequence player (and its actor) for Sequence that does not auto-play. */
	bool CreateSequencePlayer();

	/** Destroys the level sequence player and its actor, if there is one. */
	void DestroySequencePlayer();

	/**
	 * Turns Sequence into a Level Sequence asset in a new package under ContentFolder and saves it as Sequencer's Save does
	 * (UEditorLoadingAndSavingUtils::SavePackages). Returns false if the package can't be saved.
	 */
	bool SaveSequenceAsAsset(const FString& ContentFolder);

	/**
	 * Content Browser > Asset Actions > Reload on the saved Sequence: UPackageTools::ReloadPackages, answering Yes when it
	 * asks whether to discard the unsaved changes. Points Sequence at the reloaded object and drops TransformTrack and
	 * AddedTransformSection, which belonged to the replaced one. Returns false and fills OutError if the reload fails.
	 */
	bool ReloadSequenceAsset(FText& OutError);

	/** Deletes the asset SaveSequenceAsAsset made, its package file and the folders left empty under /Game. Safe to call more than once. */
	void DeleteSavedSequenceAsset();

	/** The objects the level sequence player resolves the cube's binding (CubeBindingId) to; empty without a player. */
	TArray<UObject*> GetObjectsBoundToCube() const;

	/** Moves the play head to Frame (display rate) and reads the cube's relative transform. */
	bool EvaluateCubeTransformAtFrame(int32 Frame, EUpdatePositionMethod UpdateMethod, FVector& OutLocation, FRotator& OutRotation) const;

	/** Stops playback, destroys every spawned actor, deletes the saved asset if there is one and drops the sequence. Safe to call more than once. */
	void DestroyTestContent();

	UPROPERTY(Transient)
	TObjectPtr<AStaticMeshActor> Cube;

	UPROPERTY(Transient)
	TObjectPtr<ULevelSequence> Sequence;

	/** Possessable binding of Cube in Sequence. */
	UPROPERTY(Transient)
	FGuid CubeBindingId;

	UPROPERTY(Transient)
	TObjectPtr<UMovieScene3DTransformTrack> TransformTrack;

	/** The section the test added to TransformTrack. */
	UPROPERTY(Transient)
	TObjectPtr<UMovieScene3DTransformSection> AddedTransformSection;

	UPROPERTY(Transient)
	TObjectPtr<ALevelSequenceActor> SequenceActor;

	/** The package file SaveSequenceAsAsset wrote, empty while Sequence is transient. */
	UPROPERTY(Transient)
	FString SavedPackageName;
};
