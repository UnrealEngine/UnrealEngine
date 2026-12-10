// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Containers/SortedMap.h"
#include "CoreMinimal.h"
#include "Widgets/SWidget.h"
#include "Framework/SlateDelegates.h"
#include "Misc/FrameTime.h"
#include "MovieSceneBindingProxy.h"
#include "SequencerCoreFwd.h"
#include "SequencerUtilities.generated.h"

#define UE_API SEQUENCER_API

class ACameraActor;
class ACineCameraActor;
struct FActorForWorldTransforms;
struct FAssetData;
template <typename> class TAttribute;
template <typename> class TSubclassOf;
class UActorComponent;
class UActorFactory;
class UMovieSceneDecorationContainerObject;
class UMovieSceneFolder;
class UMovieSceneTrack;
class UMovieSceneSection;
class UMovieSceneSequence;
class UMovieSceneTimeWarpGetter;
class ISequencer;
class FLevelEditorViewportClient;
class FMenuBuilder;
struct FBakingAnimationKeySettings;
struct FMovieSceneBinding;
struct FMovieScenePossessable;
struct FMovieSceneSequenceID;
struct FMovieSceneSpawnable;
struct FNotificationInfo;
class ULevelSequence;
class UMovieSceneCustomBinding;
enum class EMovieSceneBlendType : uint8;

namespace UE::Sequencer
{

class ITrackExtension;
class ISectionOwnerExtension;

struct FCreateBindingParams
{
	UE_DEPRECATED(5.4, "Please use FSequencerUtilitiesCreateBindingParams directly.")
	FCreateBindingParams(const FString& InBindingNameOverride)
		: BindingNameOverride(InBindingNameOverride)
	{}

	FCreateBindingParams()
	{}
	
	FCreateBindingParams& Name(FString&& InName)
	{
		BindingNameOverride = MoveTemp(InName);
		return *this;
	}
	FCreateBindingParams& Folder(const FName& InFolder)
	{
		DesiredFolder = InFolder;
		return *this;
	}

	FString BindingNameOverride;
	
	FName DesiredFolder;
	
	/* If true, will prefer the creation of a custom or regular Spawnable binding, unless such is incompatible with the passed in object.*/
	bool bSpawnable = false;
	/* If true, will prefer the creation of a custom Replaceable binding, unless such is incompatible with the passed in object.*/
	bool bReplaceable = false;
	/* If true, will allow the creation of custom bindings if they support the object type.*/
	bool bAllowCustomBinding = true;
	/* If true, will allow the creation of an empty binding if a UObject* passed in is nullptr*/
	bool bAllowEmptyBinding = false;
	/* If set, will attempt to replace any existing possessable binding at the provided guid and binding index */
	FGuid ReplacementGuid;
	/* Optional BindingIndex used if bReplace is true to replace a specific possessable binding*/
	int32 BindingIndex = 0;
	/* Optional pre-created custom binding to use when creating the binding.*/
	TObjectPtr<UMovieSceneCustomBinding> CustomBinding = nullptr;
	/* May be used depending on options if an asset UObject is passed in to create a custom or regular spawnable actor binding*/
	TObjectPtr<UActorFactory> ActorFactory = nullptr;
	/* Whether to set up default tracks and child components for a new binding. May be set false for example by a copy/paste which won't want that.*/
	bool bSetupDefaults = true;
	/* Optional parent binding to attach a newly created leaf binding beneath. */
	FGuid ParentBindingGuid;
};

UE_API bool GetPathToObject(UObject* InObject, TArray<UObject*>& OutObjectPath);

} // namespace UE::Sequencer

/* Paste folders params */
USTRUCT(BlueprintType)
struct FMovieScenePasteFoldersParams
{
	GENERATED_BODY()

	FMovieScenePasteFoldersParams() {}
	FMovieScenePasteFoldersParams(UMovieSceneSequence* InSequence, UMovieSceneFolder* InParentFolder = nullptr)
		: Sequence(InSequence)
		, ParentFolder(InParentFolder) {}

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Movie Scene")
	TObjectPtr<UMovieSceneSequence> Sequence;
	
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Movie Scene")
	TObjectPtr<UMovieSceneFolder> ParentFolder;
};

/** Decoration paste destination supplied alongside FMovieScenePasteSectionsParams::Tracks. */
USTRUCT(BlueprintType)
struct FMovieScenePasteDecorationTarget
{
	GENERATED_BODY()

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Movie Scene")
	TObjectPtr<UMovieSceneDecorationContainerObject> Container;

	/** Decoration the user selected directly. Hosted sections matching this decoration's GetHostedSectionClass() are routed here. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Movie Scene")
	TObjectPtr<UObject> PreferredDecoration;
};

/* Paste sections params */
USTRUCT(BlueprintType)
struct FMovieScenePasteSectionsParams
{
	GENERATED_BODY()

	FMovieScenePasteSectionsParams() {}
	FMovieScenePasteSectionsParams(const TArray<UMovieSceneTrack*>& InTracks, const TArray<int32>& InTrackRowIndices, FFrameTime InTime)
		: Tracks(InTracks)
		, TrackRowIndices(InTrackRowIndices)
		, Time(InTime) {}

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Movie Scene")
	TArray<TObjectPtr<UMovieSceneTrack>> Tracks;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Movie Scene")
	TArray<int32> TrackRowIndices;

	/** Decoration paste destinations. Each entry has at least Container or PreferredDecoration set. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Movie Scene")
	TArray<FMovieScenePasteDecorationTarget> DecorationTargets;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Movie Scene")
	FFrameTime Time;

	/** Append a paste target. Decoration info is recorded in DecorationTargets only when at least one of Container / PreferredDecoration is supplied. */
	UE_API void AddTarget(
		UMovieSceneTrack* Track,
		int32 RowIndex = INDEX_NONE,
		UMovieSceneDecorationContainerObject* DecorationContainer = nullptr,
		UObject* PreferredDecoration = nullptr);
};

/* Paste decorations params */
USTRUCT(BlueprintType)
struct FMovieScenePasteDecorationsParams
{
	GENERATED_BODY()

	FMovieScenePasteDecorationsParams() {}
	FMovieScenePasteDecorationsParams(const TArray<UMovieSceneDecorationContainerObject*>& InContainers)
		: Containers(InContainers) {}

	/** Targets to receive a clipboard decoration. Each target must be registered-compatible (via IMovieSceneModule::RegisterCompatibleDecoration) and must not already host a decoration of the same class. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Movie Scene")
	TArray<TObjectPtr<UMovieSceneDecorationContainerObject>> Containers;
};

/* Paste tracks params */
USTRUCT(BlueprintType)
struct FMovieScenePasteTracksParams
{
	GENERATED_BODY()

	FMovieScenePasteTracksParams() {}
	FMovieScenePasteTracksParams(UMovieSceneSequence* InSequence, const TArray<FMovieSceneBindingProxy>& InBindings = TArray<FMovieSceneBindingProxy>(), UMovieSceneFolder* InParentFolder = nullptr, const TArray<UMovieSceneFolder*>& InFolders = TArray<UMovieSceneFolder*>())
		: Sequence(InSequence)
		, Bindings(InBindings)
		, ParentFolder(InParentFolder)
		, Folders(InFolders) {}

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Movie Scene")
	TObjectPtr<UMovieSceneSequence> Sequence;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Movie Scene")
	TArray<FMovieSceneBindingProxy> Bindings;
	
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Movie Scene")
	TObjectPtr<UMovieSceneFolder> ParentFolder;
	
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Movie Scene")
	TArray<TObjectPtr<UMovieSceneFolder>> Folders;
};

/* Paste bindings params */
USTRUCT(BlueprintType)
struct FMovieScenePasteBindingsParams
{
	GENERATED_BODY()

	FMovieScenePasteBindingsParams(const TArray<FMovieSceneBindingProxy>& InBindings = TArray<FMovieSceneBindingProxy>(), UMovieSceneFolder* InParentFolder = nullptr, const TArray<UMovieSceneFolder*>& InFolders = TArray<UMovieSceneFolder*>(), bool bInDuplicateExistingActors = false)
		: Bindings(InBindings)
		, ParentFolder(InParentFolder)
		, Folders(InFolders)
		, bDuplicateExistingActors(bInDuplicateExistingActors) {}

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Movie Scene")
	TArray<FMovieSceneBindingProxy> Bindings;
	
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Movie Scene")
	TObjectPtr<UMovieSceneFolder> ParentFolder;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Movie Scene")
	TArray<TObjectPtr<UMovieSceneFolder>> Folders;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Movie Scene")
	bool bDuplicateExistingActors;

	/** Original (template) actor path name to world to the pasted actor */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Movie Scene")
	TMap<FName, TObjectPtr<AActor>> PastedActors;
};

USTRUCT()
struct FSequencerChangeBindingInfo
{
	GENERATED_BODY()

	FSequencerChangeBindingInfo() {}
	FSequencerChangeBindingInfo(FGuid InBindingID, int32 InBindingIndex)
		: BindingID(InBindingID)
		, BindingIndex(InBindingIndex) {}

	UPROPERTY()
	FGuid BindingID;

	UPROPERTY()
	int32 BindingIndex = -1;
};

/**
 * Helper structure to track when an sequencer is opened and closed.  Note, it will only track from when DoStartup is invoked and will not enumerate existing open sequencers.
 */
struct FOpenSequencerWatcher
{
	/**
	 * Begin watching the sequencer.
	 *
	 * @param OnStartup - will be called when we start listening for sequencer events. This will always be after engine startup if called during module load; otherwise it will be immediately called.
	 */
	UE_API void DoStartup(TFunction<void ()> StartupComplete);

	/** Invoked when a new sequencer is created. */
	UE_API void OnSequencerCreated(TSharedRef<ISequencer> InSequencer);

	/** Registered delegate when a sequencer is closed. */
	UE_API void OnSequencerClosed(TSharedRef<ISequencer> InSequencer);

	/** Internal structure for tracking sequencers. */
	struct FOpenSequencerData
	{
		/** Weak pointer to the sequencer itself, if locally opened. */
		TWeakPtr<ISequencer> WeakSequencer;

		/** Delegate handle to the Close event for the sequencer, if locally opened. */
		FDelegateHandle OnCloseEventHandle;
	};

	/** List of open sequencers currently known by the watcher. */
	TArray<FOpenSequencerData> OpenSequencers;
};

struct FSequencerUtilities
{
	/* Creates a button (used for +Section) that opens a ComboButton with a user-defined sub-menu content. */
	static UE_API TSharedRef<SWidget> MakeAddButton(FText HoverText, FOnGetContent MenuContent, const TAttribute<bool>& HoverState, TWeakPtr<ISequencer> InSequencer);
	
	/* Creates a button (used for +Section) that fires a user-defined OnClick response with no sub-menu. */
	static UE_API TSharedRef<SWidget> MakeAddButton(FText HoverText, FOnClicked OnClicked, const TAttribute<bool>& HoverState, TWeakPtr<ISequencer> InSequencer);

	static UE_API void MakeTimeWarpMenuEntry(FMenuBuilder& MenuBuilder, UE::Sequencer::TWeakViewModelPtr<UE::Sequencer::FViewModel> WeakViewModel);

	static UE_API void PopulateTimeWarpSubMenu(FMenuBuilder& MenuBuilder, TFunction<void(TSubclassOf<UMovieSceneTimeWarpGetter>)> OnTimeWarpPicked);
	
	UE_DEPRECATED(5.8, "Please use the version that takes an ISectionOwnerExtension")
	static UE_API void PopulateTimeWarpChannelSubMenu(FMenuBuilder& MenuBuilder, UE::Sequencer::TWeakViewModelPtr<UE::Sequencer::ITrackExtension> TrackModel);

	static UE_API void PopulateTimeWarpChannelSubMenu(FMenuBuilder& MenuBuilder, UE::Sequencer::TWeakViewModelPtr<UE::Sequencer::ISectionOwnerExtension> SectionOwner);

	static UE_API void CreateNewSection(UMovieSceneTrack* InTrack, TWeakPtr<ISequencer> InSequencer, int32 InRowIndex, EMovieSceneBlendType InBlendType);

	static UE_API void PopulateMenu_CreateNewSection(FMenuBuilder& MenuBuilder, int32 RowIndex, UMovieSceneTrack* Track, TWeakPtr<ISequencer> InSequencer);

	static UE_API void PopulateMenu_BlenderSubMenu(FMenuBuilder& MenuBuilder, UMovieSceneTrack* Track, TWeakPtr<ISequencer> InSequencer);

	static UE_API void PopulateMenu_SetBlendType(FMenuBuilder& MenuBuilder, UMovieSceneSection* Section, TWeakPtr<ISequencer> InSequencer);

	static UE_API void PopulateMenu_SetBlendType(FMenuBuilder& MenuBuilder, const TArray<TWeakObjectPtr<UMovieSceneSection>>& InSections, TWeakPtr<ISequencer> InSequencer);

	static UE_API TArray<FString> GetAssociatedLevelSequenceMapPackages(const ULevelSequence* InSequence);
	static UE_API TArray<FString> GetAssociatedLevelSequenceMapPackages(FName LevelSequencePackageName);

	/** 
	 * Generates a unique FName from a candidate name given a set of already existing names.  
	 * The name is made unique by appending a number to the end.
	 */
	static UE_API FName GetUniqueName(FName CandidateName, const TArray<FName>& ExistingNames);

	/** Add existing actors to Sequencer */
	static UE_API TArray<FGuid> AddActors(TSharedRef<ISequencer> Sequencer, const TArray<TWeakObjectPtr<AActor> >& InActors);

	/** Create a new camera actor and add it to Sequencer */
	static UE_API FGuid CreateCamera(TSharedRef<ISequencer> Sequencer, const bool bSpawnable, ACineCameraActor*& OutActor);

	/** Create a new camera from a rig and add it to Sequencer */
	static UE_API FGuid CreateCameraWithRig(TSharedRef<ISequencer> Sequencer, AActor* Actor, const bool bSpawnable, ACineCameraActor*& OutActor);

	static UE_API FGuid MakeNewSpawnable(TSharedRef<ISequencer> Sequencer, UObject& SourceObject, UActorFactory* ActorFactory = nullptr, bool bSetupDefaults = true, FName SpawnableName = NAME_None);

	/** Convert the requested object binding to old-style spawnable. If there are multiple objects assigned to the possessable, multiple spawnables will be created */
	static UE_API TArray<FMovieSceneSpawnable*> ConvertToSpawnable(TSharedRef<ISequencer> Sequencer, FGuid PossessableGuid);
	
	/** Convert the requested object binding and object binding index to a possessable */
	static UE_API bool CanConvertToPossessable(TSharedRef<ISequencer> Sequencer, FGuid BindingGuid, int32 BindingIndex = 0);
	static UE_API FMovieScenePossessable* ConvertToPossessable(TSharedRef<ISequencer> Sequencer, FGuid BindingGuid, int32 BindingIndex=0);

	/** Convert the selected object binding and object binding index to a custom binding of the chosen type.*/
	static UE_API bool CanConvertToCustomBinding(TSharedRef<ISequencer> Sequencer, FGuid BindingGuid, TSubclassOf<UMovieSceneCustomBinding> CustomBindingType, int32 BindingIndex = 0);
	static UE_API FMovieScenePossessable* ConvertToCustomBinding(TSharedRef<ISequencer> Sequencer, FGuid BindingGuid, TSubclassOf<UMovieSceneCustomBinding> CustomBindingType, int32 BindingIndex = 0);

	/** Copy/paste folders */
	static UE_API void CopyFolders(TSharedRef<ISequencer> Sequencer, const TArray<UMovieSceneFolder*>& Folders, FString& FoldersExportedText, FString& TracksExportedText, FString& ObjectsExportedText);
	static UE_API bool PasteFolders(const FString& TextToImport, FMovieScenePasteFoldersParams PasteFoldersParams, TArray<UMovieSceneFolder*>& OutFolders, TArray<FNotificationInfo>& OutErrors);
	static UE_API bool CanPasteFolders(const FString& TextToImport);

	UE_DEPRECATED(5.5, "CopyFolders now gathers objects and tracks within the folders. Please use CopyFolders that outputs ObjectsExportedText and TracksExportedText")
	static UE_API void CopyFolders(const TArray<UMovieSceneFolder*>& Folders, FString& ExportedText);

	/** Copy/paste tracks */
	static UE_API void CopyTracks(const TArray<UMovieSceneTrack*>& Tracks, const TArray<UMovieSceneFolder*>& InFolders, FString& ExportedText);
	static UE_API bool PasteTracks(const FString& TextToImport, FMovieScenePasteTracksParams PasteTracksParams, TArray<UMovieSceneTrack*>& OutTracks, TArray<FNotificationInfo>& OutErrors);
	static UE_API bool CanPasteTracks(const FString& TextToImport);

	/** Copy/paste sections */
	static UE_API void CopySections(const TArray<UMovieSceneSection*>& Sections, FString& ExportedText);
	static UE_API bool PasteSections(const FString& TextToImport, FMovieScenePasteSectionsParams PasteSectionsParams, TArray<UMovieSceneSection*>& OutSections, TArray<FNotificationInfo>& OutErrors);
	static UE_API bool CanPasteSections(const FString& TextToImport);

	/** Copy/paste decorations */
	static UE_API void CopyDecorations(const TArray<UObject*>& Decorations, FString& ExportedText);
	static UE_API bool PasteDecorations(const FString& TextToImport, FMovieScenePasteDecorationsParams PasteDecorationsParams, TArray<UObject*>& OutDecorations, TArray<FNotificationInfo>& OutErrors);
	static UE_API bool CanPasteDecorations(const FString& TextToImport);

	/** Copy/paste object bindings */
	static UE_API void CopyBindings(TSharedRef<ISequencer> Sequencer, const TArray<FMovieSceneBindingProxy>& Bindings, const TArray<UMovieSceneFolder*>& InFolders, FString& ExportedText);
	static UE_API void CopyBindings(TSharedRef<ISequencer> Sequencer, const TArray<FMovieSceneBindingProxy>& Bindings, const TArray<UMovieSceneFolder*>& InFolders, FOutputDevice& Ar);
	static UE_API bool PasteBindings(const FString& TextToImport, TSharedRef<ISequencer> Sequencer, FMovieScenePasteBindingsParams PasteBindingsParams, TArray<FMovieSceneBindingProxy>& OutBindings, TArray<FNotificationInfo>& OutErrors);
	static UE_API bool CanPasteBindings(TSharedRef<ISequencer> Sequencer, const FString& TextToImport);
	static UE_API TArray<FString> GetPasteBindingsObjectNames(TSharedRef<ISequencer> Sequencer, const FString& TextToImport);
	/**
	 * Recursively finds the most appropriate Resolution Context for a given Parent Guid of a Possessable
	 */

	static UE_API UObject* FindResolutionContext(TSharedRef<ISequencer> Sequencer
		, UMovieSceneSequence& InSequence
		, UMovieScene& InMovieScene
		, const FGuid& InParentGuid
		, UObject* InPlaybackContext);

	/** Utility functions for managing bindings */
	static UE_API FGuid CreateBinding(TSharedRef<ISequencer> Sequencer, UObject& InObject, const UE::Sequencer::FCreateBindingParams& Params = UE::Sequencer::FCreateBindingParams());
	static UE_API FGuid CreateOrReplaceBinding(TSharedRef<ISequencer> Sequencer, UObject* Object, const UE::Sequencer::FCreateBindingParams& Params = UE::Sequencer::FCreateBindingParams());
	static UE_API FGuid CreateOrReplaceBinding(TSharedPtr<ISequencer> Sequencer, UMovieSceneSequence* Sequence, UObject* Object, const UE::Sequencer::FCreateBindingParams& Params = UE::Sequencer::FCreateBindingParams());
	static UE_API void UpdateBindingIDs(TSharedRef<ISequencer> Sequencer, FGuid OldGuid, FGuid NewGuid);
	static UE_API FGuid AssignActor(TSharedRef<ISequencer> Sequencer, AActor* Actor, FGuid InObjectBinding);
	static UE_API void AddActorsToBinding(TSharedRef<ISequencer> Sequencer, const TArray<AActor*>& Actors, const FMovieSceneBindingProxy& ObjectBinding);
	static UE_API void AddObjectsToBinding(TSharedRef<ISequencer> Sequencer, const TArray<UObject*>& Objects, const FMovieSceneBindingProxy& ObjectBinding, UObject* ResolutionContext);
	static UE_API void ReplaceBindingWithActors(TSharedRef<ISequencer> Sequencer, const TArray<AActor*>& Actors, const FMovieSceneBindingProxy& ObjectBinding);
	static UE_API void RemoveActorsFromBinding(TSharedRef<ISequencer> Sequencer, const TArray<AActor*>& Actors, const FMovieSceneBindingProxy& ObjectBinding);
	static UE_API void RemoveAllBindings(TSharedRef<ISequencer> Sequencer, const FMovieSceneBindingProxy& ObjectBinding);
	static UE_API void RemoveInvalidBindings(TSharedRef<ISequencer> Sequencer, const FMovieSceneBindingProxy& ObjectBinding);

	static UE_API bool BakeTransform(TSharedRef<ISequencer> Sequencer, const TArray<FMovieSceneBindingProxy>& ObjectBindings, const FBakingAnimationKeySettings& InSettings);

	/** Show a failure notification message */
	static UE_API void ShowNotificationError(const FText& InText);

	/** Show a read only error if the movie scene is locked */
	static UE_API void ShowReadOnlyError();

	/** Show an error if sequence marked frames are locked */
	static UE_API void ShowMarkedFramesLockedError();

	/** Show an error if spawnable is not allowed in a movie scene*/
	static UE_API void ShowSpawnableNotAllowedError();

	// Methods exposing FSequencer functionality outside of the Sequencer module.
	// This is needed while things are moving into view-models here and there, step by step.
	static UE_API void SaveCurrentMovieSceneAs(TSharedRef<ISequencer> Sequencer);
	static UE_API void SynchronizeExternalSelectionWithSequencerSelection (TSharedRef<ISequencer> Sequencer);
	static UE_API TRange<FFrameNumber> GetTimeBounds(TSharedRef<ISequencer> Sequencer);

	// Functions allowing menus to be built for modifying bindings
	static UE_API void AddChangeClassMenu(FMenuBuilder& MenuBuilder, TSharedRef<ISequencer> Sequencer, const TArray<FSequencerChangeBindingInfo>& BindingsToConvert, TFunction<void()> OnBindingChanged);
	static UE_API void HandleTemplateActorClassPicked(UClass* ChosenClass, TSharedRef<ISequencer> Sequencer, const TArray<FSequencerChangeBindingInfo>& BindingsToConvert, TFunction<void()> OnBindingChanged);

	/** Get a movie scene sequence from a FMovideSceneSequenceID */
	static UE_API UMovieSceneSequence* GetMovieSceneSequence(TSharedPtr<ISequencer>& InSequencer, const FMovieSceneSequenceID& SequenceID);

	/** Snap sections to timeline using source timecode */
	static UE_API void SnapSectionsToTimelineUsingSourceTimecode(TSharedRef<ISequencer> Sequencer, const TArray<UMovieSceneSection*>& Sections);

	/** Sync section using source timecode */
	static UE_API void SyncSectionsUsingSourceTimecode(TSharedRef<ISequencer> Sequencer, const TArray<UMovieSceneSection*>& Sections);

	/** Attempts to automatically fix up broken actor references in the current scene */
	static UE_API void FixActorReferences(TSharedRef<ISequencer> Sequencer);

	/** Locks the current level editing viewport to the given camera actor */
	static UE_API void LockCameraActorToViewport(const TSharedPtr<ISequencer>& Sequencer, ACameraActor* CameraActor);

	/**
	 * Lock a level viewport to the first actor bound to the given binding of the focused sequence, or unlock it, as the
	 * camera lock button on the binding's row does. Without InViewportClient, locking uses one of the level editor's
	 * own viewports that Play In Editor does not cover: among those that show the actor's world, the one that owns the
	 * active viewport, then one on screen, then, for a perspective camera, one that already shows a perspective view,
	 * and where none shows the actor's world, the one that owns the active viewport, or the first of them where no
	 * viewport is active. Without InViewportClient, unlocking clears every one of the level editor's own viewports
	 * locked to the actor or, while Play In Editor or Simulate runs, to its counterpart in the other world, which it
	 * cannot find for a spawnable or for an actor in a World Partition streaming cell or a level instance. Locking
	 * switches the viewport it locks to perspective for a perspective camera unless it already shows a perspective
	 * view. A lock on an actor spawned in this engine tick takes effect only once the editor next ticks, and unlocking
	 * misses it until then. With bInRemoveCinematicLock, locking turns the camera cut lock off, clears the viewport's
	 * cinematic actor lock, and releases the other viewports this Sequencer's Camera Cut track holds while that track
	 * is being evaluated, as the Camera Cut track's lock button does, evaluating the sequence outside playback where
	 * that track may still hold or blend a viewport, which re-fires Event Repeaters and resets unkeyed changes. A lock
	 * on a viewport that shows another world releases no other viewport and evaluates nothing. Nor does a lock made
	 * while the Sequencer is bound to a running game. A Camera Cut track can still hold or take back a viewport
	 * afterwards, as another Sequencer's does while its camera cut lock is on. Without bInRemoveCinematicLock, a
	 * viewport a Camera Cut lock holds goes on showing that lock's camera. Unlocking with bInRemoveCinematicLock also
	 * clears a cinematic actor lock that resolves to no actor.
	 * @return False when the binding has no bound actor, or when locking without InViewportClient finds no level
	 * viewport to lock.
	 */
	static UE_API bool LockCameraBinding(const TSharedRef<ISequencer>& InSequencer
		, const bool bInLock
		, const FGuid& InObjectBinding
		, FLevelEditorViewportClient* const InViewportClient = nullptr
		, const bool bInRemoveCinematicLock = true);

	/**
	 * Whether the Sequencer's Camera Cut track is being evaluated and may still hold a level viewport or blend into or
	 * out of one: the camera cut lock is on, or a level viewport has a cinematic actor lock or a view modifier, whoever
	 * set it. A caller reads it before it turns the camera cut lock off or clears a cinematic actor lock, and passes it
	 * to ReleaseCameraCutViewports.
	 */
	static bool MayCameraCutDriveViewport(ISequencer& InSequencer);

	/**
	 * Release the level viewports the Sequencer's Camera Cut track holds while that track is being evaluated, for a
	 * caller that has turned the camera cut lock off, as the Camera Cut track's lock button does. That track's saved
	 * state puts views back where the user's setting asks for it and is otherwise discarded. With
	 * bInCameraCutMayDriveViewport the sequence is also evaluated, which releases a viewport whose saved state was
	 * discarded and ends a blend between cuts, unless it is playing or the call is nested in such an evaluation. A
	 * level viewport in the Sequencer's world that has its own pilot to show, with its camera view on, under a Camera
	 * Cut lock, whichever Sequencer set that lock, or under a cinematic lock on an actor that no longer exists, keeps
	 * its camera view on. Where the user's setting puts views back, such a viewport also gets the user's field of view
	 * back unless its pilot gives it a view, which then sets its own field of view. A viewport whose pilot actor has
	 * neither a root component nor a view component shows no pilot, so it is released as one without a pilot is.
	 * Outside an evaluation's phases it first reads the Sequencer's playback context again, which restores the
	 * sequence's saved state and rebuilds its playback state where the context has changed. A Sequencer bound to a
	 * running game is left alone, since the release would restore that game's view target.
	 */
	static void ReleaseCameraCutViewports(const TSharedRef<ISequencer>& InSequencer, const bool bInCameraCutMayDriveViewport);

	/**
	 * Whether any of the level editor's own viewports is locked to the first actor bound to the given binding of the
	 * focused sequence, or while Play In Editor or Simulate runs to its counterpart in the other world where that world
	 * keeps the actor's level and the actor is not transient, as a spawnable is, whichever world the viewport shows now
	 * and even where a cinematic actor lock hides that lock, until a Camera Cut track with its camera cut lock on next
	 * sets a cut on the viewport, which clears the lock, or, on a Motion Design viewport where a cinematic actor lock
	 * on another actor hides it and the pilot has an active camera component, until soon after the viewport next draws.
	 * A cinematic actor lock on the actor itself does not count, since unlocking leaves it in place. While Play In
	 * Editor runs several play worlds, an editor world actor's counterpart is looked for only in the last of them. A
	 * lock on an actor spawned in this engine tick counts only once the editor next ticks, since a viewport lock reads
	 * its actor from the actor's row in the editor's data storage, which the editor fills in then.
	 */
	static UE_API bool IsCameraBindingLocked(const TSharedRef<ISequencer>& InSequencer, const FGuid& InObjectBinding);

	/**
	 * The component a level viewport locked to the actor takes its view from, by the rule that
	 * FLevelEditorViewportClient::FindViewComponentForActor applies to the actor's own components: a selected active
	 * component that can preview wins, an actor whose default preview is off gives none without one, and otherwise the
	 * active components that can preview are taken in order, a later camera component replacing the pick. Unlike that
	 * function it keeps no answer for the frame, so a component a script just activated or selected counts.
	 * FLevelEditorViewportClient::SetActorLock drops that function's answer for an actor it locks whose data storage
	 * row the editor has filled in, so a viewport locked to the actor looks the component up again. Components of
	 * attached actors, which that function searches when the actor's default preview is on and none of its own active
	 * components can preview, are left out.
	 */
	static UE_API const UActorComponent* FindViewportViewComponent(const AActor& InActor);

	/** Returns whether the asset passes the sequence's asset reference filter */
	static UE_API bool IsValidAsset(UMovieSceneSequence* Sequence, const FAssetData& InAssetData);

	/** Collects the attach/constraint parents of the given actor */
	static UE_API void GetActorParents(const FActorForWorldTransforms& Actor, TArray<FActorForWorldTransforms>& OutParentActors);

	/** Collects the attach/constraint parents of the given actor, including sequencer constraint bindings */
	static UE_API void GetActorParentsWithAttachments(ISequencer* Sequencer, const FActorForWorldTransforms& Actor, TArray<FActorForWorldTransforms>& OutParentActors);

	/** Collects the transform key frame times of the given actor and its parents in the given range */
	static UE_API void GetActorsAndParentsKeyFrames(ISequencer* Sequencer, const FActorForWorldTransforms& Actor,
		const FFrameNumber& StartFrame, const FFrameNumber& EndFrame, TSortedMap<FFrameNumber, FFrameNumber>& OutFrameMap);
};

#undef UE_API
