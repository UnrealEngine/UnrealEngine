// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Math/Range.h"
#include "Misc/FrameNumber.h"
#include "Misc/FrameRate.h"
#include "Misc/Guid.h"
#include "ModularTestSuite.h"
#include "Templates/SharedPointer.h"
#include "UObject/SoftObjectPath.h"
#include "UObject/WeakObjectPtr.h"
#include "SequencerEditorTestSuite.generated.h"

class AStaticMeshActor;
class FUICommandInfo;
class ISequencer;
class UActorComponent;
class ULevelSequence;
class UModularTest;
class UMovieScene;
class UPackage;

namespace UE::SequencerTests
{
	/** The actor label of the Static Mesh Actor USequencerEditorTestSuite::CreateLevelSequenceWithCube spawns. */
	inline const TCHAR* const CubeActorLabel = TEXT("SM_Cube");

	/**
	 * What the project settings make a new Level Sequence: the display rate and tick resolution of
	 * Project Settings > Level Sequence (the LevelSequence.DefaultDisplayRate and LevelSequence.DefaultTickResolution console
	 * variables ULevelSequence::Initialize reads) and the playback range of Editor Preferences > Level Sequences
	 * (UMovieSceneToolsProjectSettings::DefaultStartTime and DefaultDuration, which the Level Sequence factory applies).
	 */
	struct FNewLevelSequenceDefaults
	{
		FFrameRate DisplayRate;
		FFrameRate TickResolution;
		/** The playback range in ticks. */
		TRange<FFrameNumber> PlaybackRange;
		/** The first and last display frames of the playback range, as Sequencer's To Front and To End go to them. */
		int32 FirstFrame = 0;
		int32 LastFrame = 0;
	};
}

/**
 * Editor-world suite for Sequencer specs that drive the Sequencer editor. It owns the content one test creates: a Level
 * Sequence asset made by the Content Browser's Level Sequence factory and opened in the Level Sequence editor, and a
 * StaticMeshActor labelled SM_Cube showing /Engine/BasicShapes/Cube in the editor level. Specs build that content in
 * BeforeEach and delete it in AfterEach; the helpers drive the same Sequencer code paths as the UI actions (Add Actor,
 * +Track, key buttons, transport commands, Content Browser > Delete).
 *
 * The content lives here rather than on the spec because a spec object is shared by every It it dispatches. Helpers that
 * need the open Sequencer record a fatal failure on the test, rather than crash, when it is not open.
 */
UCLASS()
class USequencerEditorTestSuite : public UEditorTestSuite
{
	GENERATED_BODY()

public:
	virtual FText GetDisplayName_Implementation() const override;

	/**
	 * Reads the project's new Level Sequence defaults, creates a Level Sequence like Content Browser > Cinematics > Level
	 * Sequence under the plugin's test content root, opens it in the Level Sequence editor and spawns SM_Cube in the editor
	 * world. Records a fatal failure on Test and returns false if any of it can't be made.
	 */
	bool CreateLevelSequenceWithCube(UModularTest& Test);

	/** Sequencer's +Add > Actor To Sequencer > SM_Cube. Returns the new binding, or an invalid guid after recording a failure. */
	FGuid AddCubeToSequencer(UModularTest& Test);

	/** +Track > <component> on an actor binding: returns the component's binding, creating it if it doesn't exist yet. */
	FGuid AddComponentBinding(UModularTest& Test, UActorComponent* Component);

	/** The binding Sequencer has for an object in the open sequence, or an invalid guid if it has none. */
	FGuid FindBinding(UModularTest& Test, UObject* Object);

	/**
	 * Content Browser > Delete on the created Level Sequence, without closing anything first. Runs what the Content
	 * Browser's delete runs (UE::Editor::Assets::OnAssetsPreDelete, then the reference scan of the FAssetDeleteModel that
	 * SDeleteAssetsDialog shows) and then the action of the button the dialog offers: "Delete" when nothing references the
	 * asset, "Force Delete" (which closes the editors on it) otherwise. Returns the number of deleted objects.
	 */
	int32 DeleteLevelSequenceFromContentBrowser(UModularTest& Test);

	/** Closes the Level Sequence editor and deletes SM_Cube and the Level Sequence. Safe to call on partially built content. */
	void DeleteCreatedContent(UModularTest& Test);

	/** Whether any asset editor (the Level Sequence editor included) is open on the asset at Path. */
	static bool IsAssetEditorOpenOn(const FSoftObjectPath& Path);

	ULevelSequence* GetLevelSequence() const;
	UMovieScene* GetMovieScene() const;
	const FSoftObjectPath& GetLevelSequencePath() const { return LevelSequencePath; }
	AStaticMeshActor* GetCube() const;
	const FGuid& GetCubeBinding() const { return CubeBinding; }

	/** The project defaults that were read when the Level Sequence was created. */
	const UE::SequencerTests::FNewLevelSequenceDefaults& GetNewLevelSequenceDefaults() const { return NewLevelSequenceDefaults; }

	/** The Sequencer the Level Sequence editor opened on the created sequence, or null once that editor is gone. */
	ISequencer* GetSequencer() const;

	/** GetSequencer(), recording a fatal failure on Test if the Level Sequence editor is not open. */
	ISequencer* RequireSequencer(UModularTest& Test) const;

	/** The display frame Sequencer's playhead is on, or INDEX_NONE after recording a failure. */
	int32 GetCurrentDisplayFrame(UModularTest& Test) const;

	/** Moves the playhead to a display frame and evaluates the sequence there, as scrubbing does. */
	void ScrubToFrame(UModularTest& Test, int32 DisplayFrame);

	/** Runs a Sequencer UI command (hotkey or transport button) through Sequencer's own command bindings. */
	bool ExecuteSequencerCommand(UModularTest& Test, const TSharedPtr<FUICommandInfo>& Command);

	/** Whether the +Track menu offers the property, i.e. Sequencer can key it on this object. */
	bool CanKeyProperty(UModularTest& Test, const UObject* Object, FName PropertyName) const;

	/** +Track > <property> on a binding: the same call FObjectBindingModel::HandlePropertyMenuItemExecute makes. */
	void AddPropertyTrack(UModularTest& Test, UObject* Object, FName PropertyName);

	/** "Add a new key at the current time" next to a property track, or the key button next to the property in the Details panel. */
	void KeyPropertyAtCurrentTime(UModularTest& Test, UObject* Object, FName PropertyName);

private:
	UPROPERTY(Transient)
	TWeakObjectPtr<ULevelSequence> LevelSequence;

	UPROPERTY(Transient)
	FSoftObjectPath LevelSequencePath;

	UPROPERTY(Transient)
	TWeakObjectPtr<AStaticMeshActor> Cube;

	UPROPERTY(Transient)
	FGuid CubeBinding;

	UPROPERTY(Transient)
	TWeakObjectPtr<UPackage> EditorWorldPackage;

	bool bEditorWorldWasDirty = false;

	UE::SequencerTests::FNewLevelSequenceDefaults NewLevelSequenceDefaults;

	// Weak: the Level Sequence editor owns the one persistent reference Sequencer allows (FSequencer::Tick ensures on extra ones).
	TWeakPtr<ISequencer> Sequencer;
};
