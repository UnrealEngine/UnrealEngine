// Copyright Epic Games, Inc. All Rights Reserved.

/**
 *
 * Control Rig Sequencer Exposure
 */

#pragma once

#include "CoreMinimal.h"
#include "UObject/ObjectMacros.h"
#include "MovieSceneBindingProxy.h"
#include "Tools/ControlRigSnapper.h"
#include "TransformNoScale.h"
#include "EulerTransform.h"
#include "MovieSceneToolsUserSettings.h"
#include "Tools/ControlRigSnapSettings.h"
#include "MovieSceneTimeUnit.h"
#include "RigSpacePickerBakeSettings.h"
#include "Filters/CurveEditorSmartReduceFilter.h"
#include "ControlRigAssetReference.h"
#include "ToolsetCore/ToolsetProvider.h"
#include "AsyncFunctionResult/AsyncFunctionResult.h"


#include "ControlRigSequencerEditorLibrary.generated.h"

#define UE_API CONTROLRIGEDITOR_API

struct FRigControlElement;
class ULevelSequence;
class UTickableConstraint;
class UTickableTransformConstraint;
class UTransformableHandle;
struct FBakingAnimationKeySettings;
struct FMergeAnimLayerSettings;
class UControlRig;
class UAnimLayer;
class UAIESelectionSets;
class UMovieSceneScriptingChannel;
class UMovieSceneControlRigParameterTrack;
class UAsyncFunctionResultVoid;

USTRUCT(BlueprintType)
struct FControlRigSequencerBindingProxy
{
	GENERATED_BODY()

	FControlRigSequencerBindingProxy()
		: ControlRig(nullptr)
		, Track(nullptr)
	{}

	FControlRigSequencerBindingProxy(const FMovieSceneBindingProxy& InProxy, UControlRig* InControlRig, UMovieSceneControlRigParameterTrack* InTrack)
		: Proxy(InProxy)
		, ControlRig(InControlRig)
		, Track(InTrack)
	{}

	UPROPERTY(BlueprintReadOnly, Category = ControlRig)
	FMovieSceneBindingProxy Proxy;

	UPROPERTY(BlueprintReadOnly, Category = ControlRig)
	TObjectPtr<UControlRig> ControlRig;

	UPROPERTY(BlueprintReadOnly, Category = ControlRig)
	TObjectPtr<UMovieSceneControlRigParameterTrack> Track;
};

UENUM(BlueprintType)
enum class EAnimToolBlendOperation : uint8
{
	Tween,
	BlendToNeighbor,
	PushPull,
	BlendRelative,
	BlendToEase,
	SmoothRough,
	ScaleFromNeighborLeft,
	ScaleFromNeighborRight,
	EasyEase,
	BlendToTrajectory,
	TimeOffset,
	BlendToNoise,
	BlendToWave,
	BlendToBuffer,
	BlendToMirror,
};


USTRUCT(BlueprintType)
struct FArrayOfRigControlValues
{
	GENERATED_BODY()

	//Name of the Control
	UPROPERTY(BlueprintReadWrite, EditAnywhere, Category = ControlRig)
	FName ControlName;

	//Array of control rig values, will correspond usually to a frame value
	UPROPERTY(BlueprintReadWrite, EditAnywhere, Category = ControlRig)
	TArray<FRigControlValue> Values;

	//cached value, may be empty but will be set after UControlRigSequencerEditorLibrary::GetControlValues
	FRigControlElement* CachedElement = nullptr;
};

UENUM(BlueprintType)
enum class EControlRigTransformSpace : uint8
{
	Local = 0,
	Global
};

USTRUCT(BlueprintType)
struct FArrayOfRigControlTransforms
{
	GENERATED_BODY()

	//Name of the Control
	UPROPERTY(BlueprintReadWrite, EditAnywhere, Category = ControlRig)
	FName ControlName;

	//Array of control rig transforms, will correspond usually to a frame value
	UPROPERTY(BlueprintReadWrite, EditAnywhere, Category = ControlRig)
	TArray<FTransform> Transforms;

	//cached value, may be empty but will be set after UControlRigSequencerEditorLibrary::BatchGetControlTransforms or BatchSetControlTransforms
	FRigControlElement* CachedElement = nullptr;
};

/** A Control Rig control's name and value type. */
USTRUCT(BlueprintType)
struct FControlRigSequencerControlInfo
{
	GENERATED_BODY()

	UPROPERTY(BlueprintReadOnly, Category = ControlRig)
	FName ControlName;

	/** Determines which GetLocalControlRig and SetLocalControlRig functions apply to the control. */
	UPROPERTY(BlueprintReadOnly, Category = ControlRig)
	ERigControlType ControlType = ERigControlType::Bool;
};

/** Animation Mode viewport display preferences, from the Control Rig edit mode and transform gizmo editor settings. */
USTRUCT(BlueprintType)
struct FControlRigAnimationModeSettings
{
	GENERATED_BODY()

	/** Editor-wide transform gizmo size offset, from -10 to 150; it also affects level and Sequencer gizmos. */
	UPROPERTY(BlueprintReadWrite, Category = ControlRig)
	float TransformGizmoSize = 0.0f;

	/** Draw hierarchy lines and dots. */
	UPROPERTY(BlueprintReadWrite, Category = ControlRig)
	bool bDisplayHierarchy = false;

	/** Draw nulls. */
	UPROPERTY(BlueprintReadWrite, Category = ControlRig)
	bool bDisplayNulls = false;

	/** Hide all control shapes and gizmos. */
	UPROPERTY(BlueprintReadWrite, Category = ControlRig)
	bool bHideControlShapes = false;

	/** Restrict viewport selection to Control Rig controls. */
	UPROPERTY(BlueprintReadWrite, Category = ControlRig)
	bool bOnlySelectRigControls = false;

	/** Transform each selected control in its own local space rather than a shared one. */
	UPROPERTY(BlueprintReadWrite, Category = ControlRig)
	bool bLocalTransformsInEachLocalSpace = true;
};

/** Completes with one transform per requested frame once the editor world has evaluated. */
UCLASS(MinimalAPI)
class UControlRigSequencerTransformsAsyncResult : public UAsyncFunctionResult
{
	GENERATED_BODY()

public:
	UPROPERTY(BlueprintReadOnly, Category = ControlRig)
	TArray<FTransform> Value;

	bool SetValue(TArray<FTransform> InValue)
	{
		return MaybeBroadcastSuccessfulCompletion(MoveTemp(InValue), Value);
	}
};

/** Completes with each control's values per requested frame once the editor world has evaluated. */
UCLASS(MinimalAPI)
class UControlRigSequencerControlValuesAsyncResult : public UAsyncFunctionResult
{
	GENERATED_BODY()

public:
	UPROPERTY(BlueprintReadOnly, Category = ControlRig)
	TArray<FArrayOfRigControlValues> Value;

	bool SetValue(TArray<FArrayOfRigControlValues> InValue)
	{
		return MaybeBroadcastSuccessfulCompletion(MoveTemp(InValue), Value);
	}
};

/** Completes with each control's transforms per requested frame once the editor world has evaluated. */
UCLASS(MinimalAPI)
class UControlRigSequencerControlTransformsAsyncResult : public UAsyncFunctionResult
{
	GENERATED_BODY()

public:
	UPROPERTY(BlueprintReadOnly, Category = ControlRig)
	TArray<FArrayOfRigControlTransforms> Value;

	bool SetValue(TArray<FArrayOfRigControlTransforms> InValue)
	{
		return MaybeBroadcastSuccessfulCompletion(MoveTemp(InValue), Value);
	}
};

/**
* Helper functions to animate Control Rigs in level sequences from Python, Blueprints, and AI tools.
*
* Invalid inputs, inaccessible or read-only assets, and failed operations raise a script error (a Python exception)
* instead of returning a sentinel. A boolean that answers a question or reports whether anything changed (for example IsolateLinkedAnimTrack)
* is a result, not an error. Most functions need the level sequence open in Sequencer, and some need Animation Mode active.
* Frame parameters are display-rate frames unless TimeUnit is TickResolution.
* Transform spaces: Local is the control's value (relative to its parent and offset), Global is Control Rig (component) space,
* and World is world space.
*/
UCLASS(MinimalAPI, meta=(Transient, ScriptName="ControlRigSequencerLibrary"))
class UControlRigSequencerEditorLibrary : public UBlueprintFunctionLibrary, public IToolsetProvider
{

	public:
	GENERATED_BODY()

public:

	//~ Begin IToolsetProvider
	virtual TArray<FName> GetToolsToHide_Implementation(const TScriptInterface<IToolsetPermissionProvider>& Provider) const override;
	//~ End IToolsetProvider

	/**
	* Get the Control Rigs shown by Animation Mode in the level editor. Requires Animation Mode to be active.
	* @return The visible Control Rigs
	*/
	UFUNCTION(BlueprintCallable, Category = "Editor Scripting | Sequencer Tools | Control Rig", meta = (AICallable, AIAccessMode = "Read"))
	static UE_API TArray<UControlRig*> GetVisibleControlRigs();

	/**
	* Get all of the control rigs and their bindings in the level sequence
	* @param LevelSequence The movie scene sequence to look for Control Rigs
	* @return returns list of Control Rigs in the level sequence.
	*/
	UFUNCTION(BlueprintCallable, Category = "Editor Scripting | Sequencer Tools | Control Rig", meta = (AICallable, AIAccessMode = "Read"))
	static UE_API TArray<FControlRigSequencerBindingProxy> GetControlRigs(ULevelSequence* LevelSequence);

	/**
	* Find or create a Control Rig track of a specific class based upon the binding
	* @param World The world used to spawn into temporarily if binding is a spawnable
	* @param LevelSequence The LevelSequence to find or create
	* @param ControlRigClass The class of the Control Rig
	* @param InBinding The binding (actor or component binding) to find or create the Control Rig track
	* @return returns Return the found or created track
	*/
	UE_DEPRECATED(5.8, "Use FindOrCreateControlRigTrackFromReference that takes an FControlRigAssetStrongReference instead.")
	UFUNCTION(BlueprintCallable, Category = "Editor Scripting | Sequencer Tools | Control Rig", meta = (DeprecatedFunction, DeprecationMessage = "Use FindOrCreateControlRigTrackFromReference that takes an FControlRigAssetStrongReference."))
	static UE_API UMovieSceneTrack* FindOrCreateControlRigTrack(UWorld* World, ULevelSequence* LevelSequence, const UClass* ControlRigClass, const FMovieSceneBindingProxy& InBinding, bool bIsLayeredControlRig = false);

	/**
	* Find or create a Control Rig Track from a Control Rig asset reference. Handles both the class-based
	* and runtime-asset-based branches of FControlRigAssetStrongReference. Track lookup matches by exact
	* class for the class branch, and by URigVMHost::GeneratedBy identity for the asset branch.
	* Creating a track activates Animation Mode in the level editor.
	* @param World Unused
	* @param LevelSequence The LevelSequence to find or create the track in; the binding must belong to it
	* @param InRef Strong reference identifying the Control Rig (class or runtime asset)
	* @param InBinding The binding (actor or component binding) to find or create the Control Rig track
	* @param bIsLayeredControlRig Create a layered (additive) rig; requires the rig to have a backwards solve event, or to be an FK rig
	* @return The found or created track
	*/
	// AutoCreateRefTerm on InRef lets the const-reference pin accept an inline literal, so the Control Rig
	// reference picker (SControlRigAssetReferenceGraphPin) is shown on the pin instead of being hidden.
	UFUNCTION(BlueprintCallable, Category = "Editor Scripting | Sequencer Tools | Control Rig", meta = (AICallable, AIAccessMode = "Write", AutoCreateRefTerm = "InRef"))
	static UE_API UMovieSceneTrack* FindOrCreateControlRigTrackFromReference(UWorld* World, ULevelSequence* LevelSequence, const FControlRigAssetStrongReference& InRef, const FMovieSceneBindingProxy& InBinding, bool bIsLayeredControlRig = false);

	/**
	* Make a Control Rig reference from an asset or class path, for use with FindOrCreateControlRigTrackFromReference,
	* BakeToControlRigFromReference, and FindControlRigTracks.
	* @param AssetOrClassPath A Control Rig asset path ("/Game/Rigs/CR_Body" or "/Game/Rigs/CR_Body.CR_Body"), or a Control Rig class path
	*                         ("/Script/ControlRig.FKControlRig" or "/Game/Rigs/CR_Body.CR_Body_C")
	* @return The reference; raises if the path does not resolve to a Control Rig
	*/
	UFUNCTION(meta = (PythonCallable, AICallable, AIAccessMode = "Read"))
	static UE_API FControlRigAssetStrongReference MakeControlRigReference(const FString& AssetOrClassPath);

	/**
	* Find the Control Rig tracks in a level sequence whose Control Rig comes from the given reference.
	* @param LevelSequence The level sequence to search
	* @param InRef The Control Rig class or asset to match
	* @return The matching Control Rigs, their tracks and bindings; empty if none match
	*/
	UFUNCTION(meta = (PythonCallable, AICallable, AIAccessMode = "Read"))
	static UE_API TArray<FControlRigSequencerBindingProxy> FindControlRigTracks(ULevelSequence* LevelSequence, const FControlRigAssetStrongReference& InRef);

	/**
	* Get the controls of a Control Rig in hierarchy order, with each control's value type.
	* @param ControlRig The Control Rig
	* @return The rig's controls
	*/
	UFUNCTION(meta = (PythonCallable, AICallable, AIAccessMode = "Read"))
	static UE_API TArray<FControlRigSequencerControlInfo> GetControlRigControls(UControlRig* ControlRig);

	/**
	* Get the names of a Control Rig's selected controls.
	* @param ControlRig The Control Rig
	* @return The selected control names; empty if none are selected
	*/
	UFUNCTION(meta = (PythonCallable, AICallable, AIAccessMode = "Read"))
	static UE_API TArray<FName> GetSelectedControlRigControls(UControlRig* ControlRig);

	/**
	* Select or deselect controls on a Control Rig. Selection drives the selection-based functions such as TweenControlRig,
	* BlendValuesOnSelected, MirrorSelectedControls, ZeroTransforms, and AddAnimLayerFromSelection.
	* @param ControlRig The Control Rig
	* @param ControlNames The controls to select or deselect; every name must exist on the rig
	* @param bSelect True to select the controls, false to deselect them
	* @param bClearSelection When selecting, true to clear the rig's current selection first; ignored when deselecting
	*/
	UFUNCTION(meta = (PythonCallable, AICallable, AIAccessMode = "Write"))
	static UE_API void SelectControlRigControls(UControlRig* ControlRig, const TArray<FName>& ControlNames, bool bSelect = true, bool bClearSelection = true);

	/**
	* Get the Animation Mode viewport display preferences. These are editor-wide user preferences and never change sequence data.
	* @return The current preferences
	*/
	UFUNCTION(meta = (PythonCallable, AICallable, AIAccessMode = "Read"))
	static UE_API FControlRigAnimationModeSettings GetAnimationModeSettings();

	/**
	* Set every Animation Mode viewport display preference and save them to the user's config. Open viewports update immediately.
	* To change some preferences only, read them with GetAnimationModeSettings, edit those fields, and pass the result back.
	* Raises a script error, changing nothing, if TransformGizmoSize is outside -10 to 150.
	* @param Settings The preferences to apply
	*/
	UFUNCTION(meta = (PythonCallable, AICallable, AIAccessMode = "Write"))
	static UE_API void SetAnimationModeSettings(const FControlRigAnimationModeSettings& Settings);

	/**
	 * C++-only helper that performs the full Control Rig track + CR instance + section setup
	 * for a binding, with the new track's creation delegated to an external callback.
	 *
	 * ADD-only: unlike FindOrCreateControlRigTrackFromReference this performs no find step
	 * and always creates a new track, so callers that don't want duplicates must check for
	 * an existing rig themselves.
	 *
	 * The caller controls WHERE the UMovieSceneControlRigParameterTrack lives. By default it
	 * is added to the object binding identified by ObjectBinding. Downstream modules that
	 * depend on Animation Mixer (e.g. MovieSceneMixedControlRigEditor) pass a callback that
	 * calls UMovieSceneAnimationMixerTrack::AddChildTrack so the CR ends up as a mixer-layer
	 * child rather than a peer of the mixer track.
	 *
	 * Editor-oriented, but callable headless: each of its three editor dependencies -
	 * Slate (menu dismissal), the active Sequencer (change notification and section
	 * selection), and the global edit-mode manager (Control Rig edit mode activation,
	 * which asserts in a commandlet) - is individually guarded. The track is created
	 * and returned either way; only those interactive side effects are skipped.
	 *
	 * Not a UFUNCTION because TFunction is not Blueprint-compatible.
	 *
	 * @param LevelSequence  The level sequence the binding lives in
	 * @param InRef  Strong reference identifying the Control Rig (class or runtime asset)
	 * @param ObjectBinding  GUID of the binding the CR is being added to
	 * @param InExistingControlRig  Optional pre-existing UControlRig to bind (nullptr = create new).
	 *                              When supplied, this - not InRef - provides the rig identity
	 *                              that gets validated.
	 * @param bIsLayeredControlRig  Whether to put the CR in additive/layered mode
	 * @param InTrackCreationCallback  How to create the underlying parameter track. Receives the
	 *                                 binding GUID and returns the new track. Pass nullptr to use
	 *                                 the default binding-owned track creation.
	 * @return  The newly created CR parameter track, or nullptr on failure. Several
	 *          rejection paths return silently, so don't rely on a log line to diagnose it.
	 */
	static UE_API UMovieSceneControlRigParameterTrack* AddControlRigToBinding(
		ULevelSequence* LevelSequence,
		const FControlRigAssetStrongReference& InRef,
		FGuid ObjectBinding,
		UControlRig* InExistingControlRig,
		bool bIsLayeredControlRig,
		TFunction<UMovieSceneControlRigParameterTrack*(FGuid)> InTrackCreationCallback);

	/**
	* Find or create a Control Rig track for each Control Rig component on the bound actor
	* @param World The world used to spawn into temporarily if binding is a spawnable
	* @param LevelSequence The LevelSequence to find or create the tracks in; the binding must belong to it
	* @param InBinding The binding (actor binding) whose Control Rig components get tracks
	* @return The found or created tracks; empty if the bound actor has no Control Rig components
	*/
	UFUNCTION(BlueprintCallable, Category = "Editor Scripting | Sequencer Tools | Control Rig", meta = (AICallable, AIAccessMode = "Write"))
	static UE_API TArray<UMovieSceneTrack*> FindOrCreateControlRigComponentTrack(UWorld* World, ULevelSequence* LevelSequence, const FMovieSceneBindingProxy& InBinding);
	
	/**
	 * Export the binding's animation to an Anim Sequence, using the level sequence focused in Sequencer. Use this instead of
	 * USequencerToolsFunctionLibrary::ExportAnimSequence when you may be exporting an anim sequence from a Spawnable that can't be created dynamically
	 * in a closed system.
	 *
	 * @param AnimSequence The existing AnimSequence asset to write into
	 * @param ExportOption The export options for the sequence, or null for defaults
	 * @param Binding Binding to export; must belong to the focused sequence and have a skeletal mesh component
	 * @param bCreateLink If true will create a link between the animation sequence and the level sequence
	 * @return True when the animation was exported (and linked, if requested)
	 */
	UFUNCTION(BlueprintCallable, Category = "Editor Scripting | Sequencer Tools | Animation", meta = (AICallable, AIAccessMode = "Write"))
	static UE_API bool ExportAnimSequenceFromSequencer(UAnimSequence* AnimSequence, UAnimSeqExportOption* ExportOption, const FMovieSceneBindingProxy& Binding, bool bCreateLink);

	/**
	 * Remove the bidirectional link between the AnimSequence owned by the given binding and its LevelSequence.
	 * @param Binding The binding whose linked AnimSequence should be unlinked
	 * @return True if a linked AnimSequence was found and unlinked
	 */
	UFUNCTION(BlueprintCallable, Category = "Editor Scripting | Sequencer Tools | Animation", meta = (AICallable, AIAccessMode = "Write"))
	static UE_API bool DeleteLinkedAnimSequence(const FMovieSceneBindingProxy& Binding);

	/**
	 * Remove the linked animation track and its linked animation sequence for the given binding.
	 * @param Binding The binding whose linked track and anim sequence should be removed
	 * @return True if a linked track was found and removed
	 */
	UFUNCTION(BlueprintCallable, Category = "Editor Scripting | Sequencer Tools | Animation", meta = (AICallable, AIAccessMode = "Write"))
	static UE_API bool DeleteLinkedAnimTrack(const FMovieSceneBindingProxy& Binding);

	/**
	 * Get the linked animation track for the given binding (read-only lookup).
	 * @param InBinding The binding to look up
	 * @return The linked UMovieSceneTrack, or nullptr if none exists
	 */
	UFUNCTION(BlueprintCallable, Category = "Editor Scripting | Sequencer Tools | Animation", meta = (AICallable, AIAccessMode = "Read"))
	static UE_API UMovieSceneTrack* GetLinkedAnimTrack(const FMovieSceneBindingProxy& InBinding);

	/**
	 * Find or create the linked animation track for the given binding. Same as Configure AutoBake in the UI.
	 * Creates the necessary track structure, linked anim sequence, and section if none exist.
	 * @param InBinding The binding to find or create the linked track for
	 * @return The linked UMovieSceneTrack, or nullptr on failure
	 */
	UFUNCTION(BlueprintCallable, Category = "Editor Scripting | Sequencer Tools | Animation", meta = (AICallable, AIAccessMode = "Write"))
	static UE_API UMovieSceneTrack* GetOrCreateLinkedAnimTrack(const FMovieSceneBindingProxy& InBinding);

	/**
	 * Set up auto-bake recorders for the linked anim sequences on the given bindings.
	 * Equivalent to the "Add AutoBake" context-menu entry in the Sequencer UI.
	 * @param InBindings The bindings to configure for auto-baking
	 */
	UFUNCTION(BlueprintCallable, Category = "Editor Scripting | Sequencer Tools | Animation", meta = (AICallable, AIAccessMode = "Write"))
	static UE_API void AddAutoBake(const TArray<FMovieSceneBindingProxy>& InBindings);

	/**
	 * Same as AddAutoBake, but links pre-created anim sequences instead of prompting for new ones.
	 * No asset creation or export options dialogs are shown. Everything is validated first: if anything is invalid an error is
	 * raised and nothing is changed. That includes a binding that already has a linked anim sequence, or a null, incompatible,
	 * repeated or already linked anim sequence.
	 * The anim sequences are only linked, not baked here: like AddAutoBake the level sequence is dirtied and the auto-bake runs when
	 * the linked track is toggled to, overwriting each anim sequence. The current export options are recorded on the link.
	 * To undo this for a binding, call DeleteLinkedAnimTrack, which removes the recorder, the link and the linked track.
	 * @param InBindings The bindings to configure for auto-baking
	 * @param InAnimSequences The anim sequences to link, one per binding in the same order. Must be the same length as InBindings,
	 *        and each entry must be compatible with the skeleton of its binding and not used for another binding.
	 */
	UFUNCTION(BlueprintCallable, Category = "Editor Scripting | Sequencer Tools | Animation", meta = (AICallable, AIAccessMode = "Write"))
	static UE_API void AddAutoBakeWithAnimSequences(const TArray<FMovieSceneBindingProxy>& InBindings, const TArray<UAnimSequence*>& InAnimSequences);

	/**
	 * Isolate or un-isolate the linked animation track for the given binding.
	 * When isolating: enables the linked anim track and disables other anim/control rig tracks.
	 * When un-isolating: restores the previous evaluation state.
	 * @param InBinding The binding whose linked track to isolate
	 * @param bIsolate True to isolate, false to un-isolate
	 * @return True if any track evaluation state was changed
	 */
	UFUNCTION(BlueprintCallable, Category = "Editor Scripting | Sequencer Tools | Animation", meta = (AICallable, AIAccessMode = "Write"))
	static UE_API bool IsolateLinkedAnimTrack(const FMovieSceneBindingProxy& InBinding, bool bIsolate);

	/**
	 * Isolate or un-isolate the linked animation tracks for every binding in the focused Sequencer movie scene.
	 * @param bIsolate True to isolate, false to un-isolate
	 * @return True if any track evaluation state was changed
	 */
	UFUNCTION(BlueprintCallable, Category = "Editor Scripting | Sequencer Tools | Animation", meta = (AICallable, AIAccessMode = "Write"))
	static UE_API bool IsolateLinkedAnimTracksForAllBindings(bool bIsolate);

	/**
	* Load anim sequence into this control rig section
	* @param MovieSceneSection The Control Rig section to load into
	* @param AnimSequence The Sequence to load
	* @param SkelMeshComp The skeletal mesh component the Control Rig is bound to; if null it is found from the section's binding, which requires the section's sequence to be focused in Sequencer
	* @param InStartFrame Frame in the level sequence to insert the animation
	* @param bUseCustomAnimRange If true we will load in a specific animation range from the anim sequence
	* @param AnimStartRange  First frame of the anim sequence to load, in the anim sequence's own frames; used if bUseCustomAnimRange is true
	* @param AnimEndRange Last frame of the anim sequence to load, in the anim sequence's own frames; used if bUseCustomAnimRange is true
	* @param TimeUnit Unit for InStartFrame, either in display rate or tick resolution; does not apply to AnimStartRange or AnimEndRange
	* @param bKeyReduce If true do key reduction based upon Tolerance, if false don't
	* @param Tolerance If reducing keys, tolerance about which keys will be removed, smaller tolerance, more keys usually.
	* @param Interpolation The key interpolation type to set the keys, defaults to EMovieSceneKeyInterpolation::SmartAuto
	* @param bResetControls If true will reset all controls to initial value on every frame
	* @param bOntoSelectedControls if true will only load onto selected controls on the Control Rig, otherwise will load onto all controls that aren't masked out
	* @return returns True if successful, False otherwise
	*/
	UFUNCTION(BlueprintCallable, Category = "Editor Scripting | Sequencer Tools | Control Rig", meta = (AICallable, AIAccessMode = "Write"))
	static UE_API bool LoadAnimSequenceIntoControlRigSectionWithRange(UMovieSceneSection* MovieSceneSection, UAnimSequence* AnimSequence, USkeletalMeshComponent* SkelMeshComp,
		FFrameNumber InStartFrame, bool bUseCustomAnimRange, FFrameNumber AnimStartRange, FFrameNumber AnimEndRange,
		EMovieSceneTimeUnit TimeUnit = EMovieSceneTimeUnit::DisplayRate, bool bKeyReduce = false, float Tolerance = 0.001f,
		EMovieSceneKeyInterpolation Interpolation = EMovieSceneKeyInterpolation::SmartAuto, bool bResetControls = true,
		bool bOntoSelectedControls = false);

	UE_DEPRECATED(5.6, "Use LoadAnimSequenceIntoControlRigSectionWithRange that takes UseCustomTimeRange")
	UFUNCTION(BlueprintCallable, Category = "Editor Scripting | Sequencer Tools | Control Rig", meta = (DeprecatedFunction, DeprecationMessage = "Use LoadAnimSequenceIntoControlRigSectionWithRange that takes UseCustomTimeRange"))
	static UE_API bool LoadAnimSequenceIntoControlRigSection(UMovieSceneSection* MovieSceneSection, UAnimSequence* AnimSequence, USkeletalMeshComponent* SkelMeshComp,
		FFrameNumber InStartFrame, EMovieSceneTimeUnit TimeUnit = EMovieSceneTimeUnit::DisplayRate, bool bKeyReduce = false, float Tolerance = 0.001f,
		EMovieSceneKeyInterpolation Interpolation = EMovieSceneKeyInterpolation::SmartAuto, bool bResetControls = true);

	/** Copy the internal parameter curves from vector control rig curves to transform curves, this is needed if a vector type is changed to transform type
	* You would run this script first, resave, and then on next reload the curves should now show up on correct curves in the transform control
	* @param InTrack Control Rig track to convert
	* @param InControlName The name of the existing Vector type control
	* @param InType The type of the control to convert, ERigControlType::Position,Rotator, or Scale
	* @return True if at least one section was converted
	*/
	UFUNCTION(BlueprintCallable, Category = "Editor Scripting | Sequencer Tools | Control Rig", meta = (AICallable, AIAccessMode = "Write"))
	static UE_API bool ControlRigCopyVectorParameterCurvesToTransform(UMovieSceneControlRigParameterTrack* InTrack,
		const FName& InControlName, ERigControlType InType);

	/**
	* Bake the current animation in the binding to a Control Rig track
	* @param World The active world
	* @param LevelSequence The LevelSequence we are baking
	* @param ControlRigClass The class of the Control Rig
	* @param ExportOptions Export options for creating an animation sequence
	* @param bKeyReduce If true do key reduction based upon Tolerance, if false don't
	* @param Tolerance If reducing keys, tolerance about which keys will be removed, smaller tolerance, more keys usually.
	* @param Binding The binding upon which to bake
	* @param bResetControls If true will reset all controls to initial value on every frame
	* @return returns True if successful, False otherwise
	*/
	UE_DEPRECATED(5.8, "Use BakeToControlRigFromReference that takes an FControlRigAssetStrongReference instead.")
	UFUNCTION(BlueprintCallable, Category = "Editor Scripting | Sequencer Tools | Control Rig", meta = (DeprecatedFunction, DeprecationMessage = "Use BakeToControlRigFromReference that takes an FControlRigAssetStrongReference."))
	static UE_API bool BakeToControlRig(UWorld* World, ULevelSequence* LevelSequence, UClass* ControlRigClass, UAnimSeqExportOption* ExportOptions, bool bReduceKeys, float Tolerance,
			const FMovieSceneBindingProxy& Binding, bool bResetControls = true);

	/**
	* Bake the current animation in the binding to a Control Rig track, replacing any existing Control Rig tracks on the binding
	* and disabling its skeletal animation track. Handles both the class-based and runtime-asset-based branches of FControlRigAssetStrongReference.
	* The rig needs a backwards solve event unless it is an FK rig.
	* @param World The active world
	* @param LevelSequence The LevelSequence we are baking; the binding must belong to it
	* @param InRef Strong reference identifying the Control Rig (class or runtime asset)
	* @param ExportOptions Export options for creating an animation sequence
	* @param bReduceKeys If true do key reduction based upon Tolerance, if false don't
	* @param Tolerance If reducing keys, tolerance about which keys will be removed, smaller tolerance, more keys usually.
	* @param Binding The binding upon which to bake
	* @param bResetControls If true will reset all controls to initial value on every frame
	* @return returns True if successful, False otherwise
	*/
	// AutoCreateRefTerm on InRef lets the const-reference pin accept an inline literal, so the Control Rig
	// reference picker (SControlRigAssetReferenceGraphPin) is shown on the pin instead of being hidden.
	UFUNCTION(BlueprintCallable, Category = "Editor Scripting | Sequencer Tools | Control Rig", meta = (AICallable, AIAccessMode = "Write", AutoCreateRefTerm = "InRef"))
	static UE_API bool BakeToControlRigFromReference(UWorld* World, ULevelSequence* LevelSequence, const FControlRigAssetStrongReference& InRef, UAnimSeqExportOption* ExportOptions, bool bReduceKeys, float Tolerance,
			const FMovieSceneBindingProxy& Binding, bool bResetControls = true);

	/**
	* Perform the Smart Reduce filter over the specified control rig section in the current open level sequence. Note existing
	* functions like LoadAnimSequenceIntoControlRigSection and BakeToControlRig, will still use the old key reduction algorithm,
	* so if you want to bake and then key reduce with the new function, set the bKeyReduce param as false with those functions,
	* but then call this function after.
	* ReduceParams is an output-only parameter in Blueprint and Python, so the default parameters are always used; use SmartReduceSection to pass parameters.
	* @param ReduceParams Key reduction parameters
	* @param MovieSceneSection The Control rig section we want to reduce
	* @return True if the section was reduced
	*/
	UFUNCTION(BlueprintCallable, Category = "Editor Scripting | Sequencer Tools | Control Rig")
	static UE_API bool SmartReduce(FSmartReduceParams& ReduceParams, UMovieSceneSection* MovieSceneSection);

	/**
	* Perform the Smart Reduce filter over a Control Rig section in the level sequence open in Sequencer.
	* @param MovieSceneSection The Control Rig section to reduce
	* @param ReduceParams Key reduction parameters
	* @return True if the section was reduced
	*/
	UFUNCTION(meta = (PythonCallable, AICallable, AIAccessMode = "Write"))
	static UE_API bool SmartReduceSection(UMovieSceneSection* MovieSceneSection, const FSmartReduceParams& ReduceParams);

	/**
	* Bake (resample) all keys on the specified control rig section at a fixed display-frame interval.
	* @param BakeInterval The interval, in display-rate frames, between baked keys; must be at least 1
	* @param MovieSceneSection The Control rig section we want to bake
	* @return True if the section was baked
	*/
	UFUNCTION(BlueprintCallable, Category = "Editor Scripting | Sequencer Tools | Control Rig", meta = (AICallable, AIAccessMode = "Write"))
	static UE_API bool BakeKeys(FFrameNumber BakeInterval, UMovieSceneSection* MovieSceneSection);


	/**
	* Bake the constraint to keys based on the passed in frames. This will use the open sequencer to bake. See ConstraintsScriptingLibrary to get the list of available constraints
	* @param World The active world
	* @param Constraint The Constraint to bake. After baking it will be keyed to be inactive of the range of frames that are baked
	* @param Frames The frames to bake, if the array is empty it will use the active time ranges of the constraint to determine where it should bake
	* @param TimeUnit Unit for all frame and time values, either in display rate or tick resolution
	* @return Returns True if successful, False otherwise
	*/
	UFUNCTION(BlueprintCallable, Category = "Editor Scripting | Sequencer Tools | Control Rig", meta = (AICallable, AIAccessMode = "Write"))
	static UE_API bool BakeConstraint(UWorld* World, UTickableConstraint* Constraint, const TArray<FFrameNumber>& Frames, EMovieSceneTimeUnit TimeUnit = EMovieSceneTimeUnit::DisplayRate);

	/**
	* Bake the constraint to keys based on the passed in settings. This will use the open sequencer to bake. See ConstraintsScriptingLibrary to get the list of available constraints
	* InConstraints is an output-only parameter in Blueprint and Python, so no constraints can be passed; use BakeConstraintsWithSettings instead.
	* @param World The active world
	* @param InConstraints The Constraints to bake.  After baking they will be keyed to be inactive of the range of frames that are baked
	* @param InSettings Settings to use for baking
	* @return True if the constraints were baked
	*/
	UFUNCTION(BlueprintCallable, Category = "Editor Scripting | Sequencer Tools | Control Rig")
	static UE_API bool BakeConstraints(UWorld* World, TArray<UTickableConstraint*>& InConstraints,const FBakingAnimationKeySettings& InSettings);

	/**
	* Bake transform constraints to keys over the frame range in Settings, using the level sequence open in Sequencer.
	* After baking, each constraint is keyed inactive over the baked range.
	* @param World The active world
	* @param Constraints The transform constraints to bake
	* @param Settings Frame range and key settings for baking; frames are in tick resolution
	* @return True if the constraints were baked
	*/
	UFUNCTION(meta = (PythonCallable, AICallable, AIAccessMode = "Write"))
	static UE_API bool BakeConstraintsWithSettings(UWorld* World, const TArray<UTickableConstraint*>& Constraints, const FBakingAnimationKeySettings& Settings);

	/**
	* Add a constraint. When a level sequence is open in Sequencer the constraint is keyed active at the current time, otherwise it is added as a static constraint.
	* @param World The active world
	* @param InType Type of constraint to create
	* @param InChild The handle to the transformable to be constrained
	* @param InParent The handle to the parent of the constraint
	* @param bMaintainOffset Whether to maintain offset between child and parent when setting the constraint
	* @return The created constraint
	*/
	UFUNCTION(BlueprintCallable, Category = "Editor Scripting | Sequencer Tools | Control Rig", meta = (AICallable, AIAccessMode = "Write"))
	static UE_API UTickableConstraint* AddConstraint(UWorld* World, ETransformConstraintType InType, UTransformableHandle* InChild, UTransformableHandle* InParent, const bool bMaintainOffset);
	
	/**
	* Get the constraint keys for the specified constraint
	* @param InConstraint The constraint to get
	* @param ConstraintSection Section containing the constraint channel
	* @param OutBools Array of whether or not it's active at the specified times
	* @param OutFrames The Times for the keys
	* @param TimeUnit Unit for the time params, either in display rate or tick resolution
	* @return True if the keys were read; both arrays are empty when the channel has no keys
	*/
	UFUNCTION(BlueprintCallable, Category = "Editor Scripting | Sequencer Tools | Control Rig", meta = (AICallable, AIAccessMode = "Read"))
	static UE_API bool GetConstraintKeys(UTickableConstraint* InConstraint, UMovieSceneSection* ConstraintSection,TArray<bool>& OutBools, TArray<FFrameNumber>& OutFrames, EMovieSceneTimeUnit TimeUnit = EMovieSceneTimeUnit::DisplayRate);
	
	/**
	* Set the constraint active key in the current open Sequencer
	* @param InConstraint The constraint to set the key
	* @param bActive Whether or not it's active
	* @param InFrame Time to set the value
	* @param TimeUnit Unit for the time params, either in display rate or tick resolution
	* @return True if a key was set; false when the constraint already has that active state at that time
	*/
	UFUNCTION(BlueprintCallable, Category = "Editor Scripting | Sequencer Tools | Control Rig", meta = (AICallable, AIAccessMode = "Write"))
	static UE_API bool SetConstraintActiveKey(UTickableConstraint* InConstraint, bool bActive, FFrameNumber InFrame, EMovieSceneTimeUnit TimeUnit = EMovieSceneTimeUnit::DisplayRate);

	/**
	* Get all constraints for this object, which is described by a transformable handle
	* @param InWorld The world whose constraints to search
	* @param InChild The handle to look for constraints controlling it
	* @return The constraints whose child is this handle; empty if it is not constrained
	*/
	UFUNCTION(BlueprintCallable, Category = "Editor Scripting | Sequencer Tools | Control Rig", meta = (AICallable, AIAccessMode = "Read"))
	static UE_API TArray <UTickableConstraint*> GetConstraintsForHandle(UWorld* InWorld, const UTransformableHandle* InChild);

	/** Move the constraint active key in the current open Sequencer. This does not compensate the constrained animation; call Compensate afterwards if needed.
	* @param Constraint The constraint whose key to move
	* @param ConstraintSection Section containing the constraint channel
	* @param InTime Original time of the constraint key
	* @param InNewTime New time for the constraint key
	* @param TimeUnit Unit for the time params, either in display rate or tick resolution
	* @return True if the key was moved
	*/
	UFUNCTION(BlueprintCallable, Category = "Editor Scripting | Sequencer Tools | Control Rig", meta = (AICallable, AIAccessMode = "Write"))
	static UE_API bool MoveConstraintKey(UTickableConstraint* Constraint, UMovieSceneSection* ConstraintSection, FFrameNumber InTime, FFrameNumber InNewTime, EMovieSceneTimeUnit TimeUnit = EMovieSceneTimeUnit::DisplayRate);

	/** Delete the Key for the Constraint at the specified time. This does not compensate the constrained animation; call Compensate afterwards if needed.
	* @param Constraint The constraint whose key to delete
	* @param ConstraintSection Section containing the constraint channel
	* @param InTime Time of the key to delete
	* @param TimeUnit Unit for the InTime, either in display rate or tick resolution
	* @return True if the key was deleted
	*/
	UFUNCTION(BlueprintCallable, Category = "Editor Scripting | Sequencer Tools | Control Rig", meta = (AICallable, AIAccessMode = "Write"))
	static UE_API bool DeleteConstraintKey(UTickableConstraint* Constraint, UMovieSceneSection* ConstraintSection, FFrameNumber InTime, EMovieSceneTimeUnit TimeUnit = EMovieSceneTimeUnit::DisplayRate);
	/**
	* Compensate the constrained animation at the specified time so the child keeps its world transform across the constraint switch.
	* @param InConstraint The transform constraint to compensate
	* @param InTime Time to compensate
	* @param TimeUnit Unit for the InTime, either in display rate or tick resolution
	* @return True once compensation ran
	*/
	UFUNCTION(BlueprintCallable, Category = "Editor Scripting | Sequencer Tools | Control Rig", meta = (AICallable, AIAccessMode = "Write"))
	static UE_API bool Compensate(UTickableConstraint* InConstraint,  FFrameNumber InTime, EMovieSceneTimeUnit TimeUnit = EMovieSceneTimeUnit::DisplayRate);

	/**
	* Compensate the constrained animation at every key of the constraint's active channel.
	* @param InConstraint The transform constraint to compensate
	* @return True once compensation ran
	*/
	UFUNCTION(BlueprintCallable, Category = "Editor Scripting | Sequencer Tools | Control Rig", meta = (AICallable, AIAccessMode = "Write"))
	static UE_API bool CompensateAll(UTickableConstraint* InConstraint);

	/**
	* Perform a Tween operation on the Control Rig's selected controls at the current Sequencer time.
	* @param LevelSequence The LevelSequence focused in Sequencer
	* @param ControlRig The Control Rig to tween.
	* @param TweenValue The tween value to use, range from -1(blend to previous) to 1(blend to next)
	* @return True once the tween was applied
	*/
	UFUNCTION(BlueprintCallable, Category = "Editor Scripting | Sequencer Tools | Control Rig", meta = (AICallable, AIAccessMode = "Write"))
	static UE_API bool TweenControlRig(ULevelSequence* LevelSequence, UControlRig* ControlRig, float TweenValue);
	
	/**
	* Perform the specified blend operation on the selected keys in the curve editor, or on the selected Control Rig controls at the current time.
	* Requires Animation Mode to be active.
	* TimeOffset, BlendToNoise, and BlendToWave only blend a curve editor key selection; they do not fall back to selected Control Rig controls.
	* BlendToBuffer blends the key selection, or every key of every curve currently drawn in the curve editor if none is selected.
	* BlendToMirror blends the curve editor key selection, falling back to a Sequencer panel key selection and then to the
	* selected Control Rig controls at the current time, toward their mirrored pose.
	* @param LevelSequence The LevelSequence focused in Sequencer
	* @param BlendOperation The operation to perform
	* @param BlendValue The blend value to use, range from -1(blend to previous) to 1(blend to next)
	* @return True if something was blended
	*/
	UFUNCTION(BlueprintCallable, Category = "Editor Scripting | Sequencer Tools | Control Rig", meta = (AICallable, AIAccessMode = "Write"))
	static UE_API bool BlendValuesOnSelected(ULevelSequence* LevelSequence, EAnimToolBlendOperation BlendOperation, 
		float BlendValue);

	/**
	* Peform a Snap operation to snap the children to the parent. 
	* @param LevelSequence Active Sequence to snap
	* @param StartFrame Beginning of the snap
	* @param EndFrame End of the snap
	* @param ChildrenToSnap The children objects that snap and get keys set onto. They need to live in an active Sequencer in the level editor
	* @param ParentToSnap The parent object to snap relative to. If animated, it needs to live in an active Sequencer in the level editor
	* @param SnapSettings Settings to use
	* @param TimeUnit Unit for frame values, either in display rate or tick resolution
	* @return True if the snap succeeded
	*/
	UFUNCTION(BlueprintCallable, Category = "Editor Scripting | Sequencer Tools | Control Rig", meta = (AICallable, AIAccessMode = "Write"))
	static UE_API bool SnapControlRig(ULevelSequence* LevelSequence, FFrameNumber StartFrame, FFrameNumber EndFrame, const FControlRigSnapperSelection& ChildrenToSnap,
		const FControlRigSnapperSelection& ParentToSnap, const UControlRigSnapSettings* SnapSettings, EMovieSceneTimeUnit TimeUnit = EMovieSceneTimeUnit::DisplayRate);
	
	/**
	* Get Actors World Transform at a specific time
	* @param LevelSequence Active Sequence to get transform for
	* @param Actor The actor
	* @param Frame Time to get the transform
	* @param TimeUnit Unit for frame values, either in display rate or tick resolution
	* @return Returns World Transform
	*/
	UFUNCTION(BlueprintCallable, Category = "Editor Scripting | Sequencer Tools | Control Rig", meta = (AICallable, AIAccessMode = "Read"))
	static UE_API FTransform GetActorWorldTransform(ULevelSequence* LevelSequence,AActor* Actor, FFrameNumber Frame, EMovieSceneTimeUnit TimeUnit = EMovieSceneTimeUnit::DisplayRate);

	/**
	* Get Actors World Transforms at specific times
	* @param LevelSequence Active Sequence to get transform for
	* @param Actor The actor
	* @param Frames Times to get the transform
	* @param TimeUnit Unit for frame values, either in display rate or tick resolution
	* @return Returns World Transforms
	*/
	UFUNCTION(BlueprintCallable, Category = "Editor Scripting | Sequencer Tools | Control Rig", meta = (AICallable, AIAccessMode = "Read"))
	static UE_API TArray<FTransform> GetActorWorldTransforms(ULevelSequence* LevelSequence, AActor* Actor, const TArray<FFrameNumber>& Frames, EMovieSceneTimeUnit TimeUnit = EMovieSceneTimeUnit::DisplayRate);

	/**
	* Get SkeletalMeshComponent World Transform at a specific time
	* @param LevelSequence Active Sequence to get transform for
	* @param SkeletalMeshComponent The SkeletalMeshComponent
	* @param Frame Time to get the transform
	* @param TimeUnit Unit for frame values, either in display rate or tick resolution
	* @param ReferenceName Optional socket or bone name on the component; NAME_None returns the component's transform
	* @return Returns World Transform
	*/
	UFUNCTION(BlueprintCallable, Category = "Editor Scripting | Sequencer Tools | Control Rig", meta = (AICallable, AIAccessMode = "Read"))
	static UE_API FTransform GetSkeletalMeshComponentWorldTransform(ULevelSequence* LevelSequence, USkeletalMeshComponent* SkeletalMeshComponent, FFrameNumber Frame,
		EMovieSceneTimeUnit TimeUnit = EMovieSceneTimeUnit::DisplayRate,FName ReferenceName = NAME_None);

	/**
	* Get SkeletalMeshComponents World Transforms at specific times
	* @param LevelSequence Active Sequence to get transform for
	* @param SkeletalMeshComponent The SkeletalMeshComponent
	* @param Frames Times to get the transform
	* @param TimeUnit Unit for frame values, either in display rate or tick resolution
	* @param ReferenceName Optional socket or bone name on the component; NAME_None returns the component's transform
	* @return Returns World Transforms
	*/
	UFUNCTION(BlueprintCallable, Category = "Editor Scripting | Sequencer Tools | Control Rig", meta = (AICallable, AIAccessMode = "Read"))
	static UE_API TArray<FTransform> GetSkeletalMeshComponentWorldTransforms(ULevelSequence* LevelSequence, USkeletalMeshComponent* SkeletalMeshComponent, const TArray<FFrameNumber>& Frames, 
		EMovieSceneTimeUnit TimeUnit = EMovieSceneTimeUnit::DisplayRate,FName ReferenceName = NAME_None);

	/**
	* Sets the interaction state of the single-frame SetLocalControlRig* functions (default is False). The multi-frame setters ignore it.
	* @param bIsInteracting If True the single-frame SetLocalControlRig* functions behave as if the control were being interacted with, so interaction events fire.
	*/
	UFUNCTION(BlueprintCallable, Category = "Editor Scripting | Sequencer Tools | Control Rig")
	static UE_API void SetInteraction(bool bIsInteracting);

	/**
	* Get an array per frame of specified control rig values for the specified control names. Use URigHierarchy::Get*FromControlValue functions to convert these
	* FRigControlValue to Bool,Rotator,EulerTransform, etc..
	* @param LevelSequence Active Sequence to get values for, if not set will use the level sequence open in Sequencer
	* @param ControlRig The ControlRig
	* @param ControlNames Names of the Controls
	* @param Frames Times to get the values
	* @param TimeUnit Unit for frame values, either in display rate or tick resolution
	* @return Returns an array per control containing control values for each frame. Note that that lhe length of this array may not be equal to the length of the Control Names array
	* if there are invalid ControlNames
	*/
	UFUNCTION(BlueprintCallable, Category = "Editor Scripting | Sequencer Tools | Control Rig", meta = (AICallable, AIAccessMode = "Read"))
	static UE_API TArray<FArrayOfRigControlValues> GetControlValues(ULevelSequence* LevelSequence, UControlRig* ControlRig, const TArray<FName>& ControlNames, const TArray<FFrameNumber>& Frames, 
		EMovieSceneTimeUnit TimeUnit = EMovieSceneTimeUnit::DisplayRate);
	

	/**
	* Get an array per frame of specified control rig transforms for the specified control names. 
	* @param LevelSequence Active Sequence to get values for, if not set will use the level sequence open in Sequencer
	* @param ControlRig The ControlRig
	* @param ControlNames Names of the Controls
	* @param Frames Times to get the values
	* @param Space Local returns each control's value (relative to its parent and offset); Global returns Control Rig (component) space, not world space
	* @param TimeUnit Unit for frame values, either in display rate or tick resolution
	* @return Returns an array per control containing transforms for each frame. Note that that lhe length of this array may not be equal to the length of the ControlNames array
	* if there are invalid Control names
	*/
	UFUNCTION(BlueprintCallable, Category = "Editor Scripting | Sequencer Tools | Control Rig", meta = (AICallable, AIAccessMode = "Read"))
	static UE_API TArray<FArrayOfRigControlTransforms> BatchGetControlTransforms(ULevelSequence* LevelSequence, UControlRig* ControlRig, const TArray<FName>& ControlNames, const TArray<FFrameNumber>& Frames,
		EControlRigTransformSpace Space, EMovieSceneTimeUnit TimeUnit = EMovieSceneTimeUnit::DisplayRate);

	/**
	* Set from Control transforms for different controls in the specified space at different frames
	* @param LevelSequence Level sequence to key; it must be open and focused in Sequencer. If null the focused sequence is used
	* @param ControlRig The ControlRig
	* @param Controls The set of Controls with their transforms, the CachedElements may get set on this if not set
	* @param Frames Times to set the transforms; each control must have one transform per frame
	* @param Space Local sets each control's value (relative to its parent and offset); Global sets Control Rig (component) space, not world space
	* @param OptionalSectionToSet The section that should get the keys, if not set, it will use the current section to key setup on the track.
	* @param TimeUnit Unit for frame values, either in display rate or tick resolution
	* @return Returns true if successful, false otherwise
	*/
	UFUNCTION(BlueprintCallable, Category = "Editor Scripting | Sequencer Tools | Control Rig", meta = (AICallable, AIAccessMode = "Write"))
	static UE_API bool BatchSetControlTransforms(ULevelSequence* LevelSequence, UControlRig* ControlRig, const TArray<FArrayOfRigControlTransforms>& Controls, const TArray<FFrameNumber>& Frames,
		EControlRigTransformSpace Space, UMovieSceneControlRigParameterSection* OptionalSectionToSet = nullptr, EMovieSceneTimeUnit TimeUnit = EMovieSceneTimeUnit::DisplayRate);

	/**
	* Get ControlRig Control's World Transform at a specific time
	* @param LevelSequence Active Sequence to get transform for
	* @param ControlRig The ControlRig
	* @param ControlName Name of the Control
	* @param Frame Time to get the transform
	* @param TimeUnit Unit for frame values, either in display rate or tick resolution
	* @return Returns World Transform
	*/
	UFUNCTION(BlueprintCallable, Category = "Editor Scripting | Sequencer Tools | Control Rig", meta = (AICallable, AIAccessMode = "Read"))
	static UE_API FTransform GetControlRigWorldTransform(ULevelSequence* LevelSequence, UControlRig* ControlRig, FName ControlName, FFrameNumber Frame,
		EMovieSceneTimeUnit TimeUnit = EMovieSceneTimeUnit::DisplayRate);

	/**
	* Get ControlRig Control's World Transforms at specific times
	* @param LevelSequence Active Sequence to get transform for
	* @param ControlRig The ControlRig
	* @param ControlName Name of the Control 
	* @param Frames Times to get the transform
	* @param TimeUnit Unit for frame values, either in display rate or tick resolution
	* @return Returns World Transforms
	*/
	UFUNCTION(BlueprintCallable, Category = "Editor Scripting | Sequencer Tools | Control Rig", meta = (AICallable, AIAccessMode = "Read"))
	static UE_API TArray<FTransform> GetControlRigWorldTransforms(ULevelSequence* LevelSequence, UControlRig* ControlRig, FName ControlName, const TArray<FFrameNumber>& Frames,
		EMovieSceneTimeUnit TimeUnit = EMovieSceneTimeUnit::DisplayRate);

	/**
	* Set ControlRig Control's World Transform at a specific time
	* @param LevelSequence Active Sequence to set transforms for. Must be loaded in Level Editor.
	* @param ControlRig The ControlRig
	* @param ControlName Name of the Control
	* @param Frame Time to set the transform
	* @param WorldTransform World Transform to set
	* @param TimeUnit Unit for frame values, either in display rate or tick resolution
	* @param bSetKey Whether or not to set a key.
	*/
	UFUNCTION(BlueprintCallable, Category = "Editor Scripting | Sequencer Tools | Control Rig", meta = (AICallable, AIAccessMode = "Write"))
	static UE_API void SetControlRigWorldTransform(ULevelSequence* LevelSequence, UControlRig* ControlRig, FName ControlName, FFrameNumber Frame, const FTransform& WorldTransform,
		EMovieSceneTimeUnit TimeUnit = EMovieSceneTimeUnit::DisplayRate, bool bSetKey = true);

	/**
	* Set ControlRig Control's World Transforms at a specific times.
	* @param LevelSequence Active Sequence to set transforms for. Must be loaded in Level Editor.
	* @param ControlRig The ControlRig
	* @param ControlName Name of the Control
	* @param Frames Times to set the transform
	* @param WorldTransforms World Transforms to set, one per entry in Frames; nothing is set if the counts differ
	* @param TimeUnit Unit for frame values, either in display rate or tick resolution
	*/
	UFUNCTION(BlueprintCallable, Category = "Editor Scripting | Sequencer Tools | Control Rig", meta = (AICallable, AIAccessMode = "Write"))
	static UE_API void SetControlRigWorldTransforms(ULevelSequence* LevelSequence, UControlRig* ControlRig, FName ControlName, const TArray<FFrameNumber>& Frames, 
		 const TArray<FTransform>& WorldTransforms, EMovieSceneTimeUnit TimeUnit = EMovieSceneTimeUnit::DisplayRate);
	
	/**
	* Get ControlRig Control's float value at a specific time
	* @param LevelSequence The LevelSequence focused in Sequencer; raises if a different sequence is focused
	* @param ControlRig The ControlRig
	* @param ControlName Name of the Control, should be a float control
	* @param Frame Time to get the value
	* @param TimeUnit Unit for frame values, either in display rate or tick resolution
	* @return Returns Value at that time
	*/
	UFUNCTION(BlueprintCallable, Category = "Editor Scripting | Sequencer Tools | Control Rig", meta = (AICallable, AIAccessMode = "Read"))
	static UE_API float GetLocalControlRigFloat(ULevelSequence* LevelSequence, UControlRig* ControlRig, FName ControlName, FFrameNumber Frame,
		EMovieSceneTimeUnit TimeUnit = EMovieSceneTimeUnit::DisplayRate);

	/**
	* Get ControlRig Control's float values at specific times
	* @param LevelSequence The LevelSequence focused in Sequencer; raises if a different sequence is focused
	* @param ControlRig The ControlRig
	* @param ControlName Name of the Control, should be a float control
	* @param Frames Times to get the values
	* @param TimeUnit Unit for frame values, either in display rate or tick resolution
	* @return Returns Values at those times
	*/
	UFUNCTION(BlueprintCallable, Category = "Editor Scripting | Sequencer Tools | Control Rig", meta = (AICallable, AIAccessMode = "Read"))
	static UE_API TArray<float> GetLocalControlRigFloats(ULevelSequence* LevelSequence, UControlRig* ControlRig, FName ControlName, const TArray<FFrameNumber>& Frames,
		EMovieSceneTimeUnit TimeUnit = EMovieSceneTimeUnit::DisplayRate);

	/**
	* Set ControlRig Control's float value at specific time
	* @param LevelSequence The LevelSequence to set the value in; it must be open and focused in Sequencer when bSetKey is true
	* @param ControlRig The ControlRig
	* @param ControlName Name of the Control, should be a float control
	* @param Frame Time to set the value
	* @param Value The value to set
	* @param TimeUnit Unit for frame values, either in display rate or tick resolution
	* @param bSetKey If True set a key (requires the sequence to be focused in Sequencer); if not just set the value
	*/
	UFUNCTION(BlueprintCallable, Category = "Editor Scripting | Sequencer Tools | Control Rig", meta = (AICallable, AIAccessMode = "Write"))
	static UE_API void SetLocalControlRigFloat(ULevelSequence* LevelSequence, UControlRig* ControlRig, FName ControlName, FFrameNumber Frame, float Value,
		EMovieSceneTimeUnit TimeUnit = EMovieSceneTimeUnit::DisplayRate,bool bSetKey = true);

	/**
	* Set ControlRig Control's float values at specific times
	* @param LevelSequence The LevelSequence to key; it must be open and focused in Sequencer. Every value is keyed
	* @param ControlRig The ControlRig
	* @param ControlName Name of the Control, should be a float control
	* @param Frames Times to set the values
	* @param Values The values to set at those times; must have one value per frame
	* @param TimeUnit Unit for frame values, either in display rate or tick resolution
	*/
	UFUNCTION(BlueprintCallable, Category = "Editor Scripting | Sequencer Tools | Control Rig", meta = (AICallable, AIAccessMode = "Write"))
	static UE_API void SetLocalControlRigFloats(ULevelSequence* LevelSequence, UControlRig* ControlRig, FName ControlName, const TArray<FFrameNumber>& Frames, const TArray<float> Values,
		EMovieSceneTimeUnit TimeUnit = EMovieSceneTimeUnit::DisplayRate);

	/**
	* Get ControlRig Control's bool value at a specific time
	* @param LevelSequence The LevelSequence focused in Sequencer; raises if a different sequence is focused
	* @param ControlRig The ControlRig
	* @param ControlName Name of the Control, should be a bool control
	* @param Frame Time to get the value
	* @param TimeUnit Unit for frame values, either in display rate or tick resolution
	* @return Returns Value at that time
	*/
	UFUNCTION(BlueprintCallable, Category = "Editor Scripting | Sequencer Tools | Control Rig", meta = (AICallable, AIAccessMode = "Read"))
	static UE_API bool GetLocalControlRigBool(ULevelSequence* LevelSequence, UControlRig* ControlRig, FName ControlName, FFrameNumber Frame,
		EMovieSceneTimeUnit TimeUnit = EMovieSceneTimeUnit::DisplayRate);

	/**
	* Get ControlRig Control's bool values at specific times
	* @param LevelSequence The LevelSequence focused in Sequencer; raises if a different sequence is focused
	* @param ControlRig The ControlRig
	* @param ControlName Name of the Control, should be a bool control
	* @param Frames Times to get the values
	* @param TimeUnit Unit for frame values, either in display rate or tick resolution
	* @return Returns Values at those times
	*/
	UFUNCTION(BlueprintCallable, Category = "Editor Scripting | Sequencer Tools | Control Rig", meta = (AICallable, AIAccessMode = "Read"))
	static UE_API TArray<bool> GetLocalControlRigBools(ULevelSequence* LevelSequence, UControlRig* ControlRig, FName ControlName, const TArray<FFrameNumber>& Frames,
		EMovieSceneTimeUnit TimeUnit = EMovieSceneTimeUnit::DisplayRate);

	/**
	* Set ControlRig Control's bool value at specific time
	* @param LevelSequence The LevelSequence to set the value in; it must be open and focused in Sequencer when bSetKey is true
	* @param ControlRig The ControlRig
	* @param ControlName Name of the Control, should be a bool control
	* @param Frame Time to set the value
	* @param Value The value to set
	* @param TimeUnit Unit for frame values, either in display rate or tick resolution
	* @param bSetKey If True set a key (requires the sequence to be focused in Sequencer); if not just set the value
	*/
	UFUNCTION(BlueprintCallable, Category = "Editor Scripting | Sequencer Tools | Control Rig", meta = (AICallable, AIAccessMode = "Write"))
	static UE_API void SetLocalControlRigBool(ULevelSequence* LevelSequence, UControlRig* ControlRig, FName ControlName, FFrameNumber Frame, bool Value,
		EMovieSceneTimeUnit TimeUnit = EMovieSceneTimeUnit::DisplayRate, bool bSetKey = true);

	/**
	* Set ControlRig Control's bool values at specific times
	* @param LevelSequence The LevelSequence to key; it must be open and focused in Sequencer. Every value is keyed
	* @param ControlRig The ControlRig
	* @param ControlName Name of the Control, should be a bool control
	* @param Frames Times to set the values
	* @param Values The values to set at those times; must have one value per frame
	* @param TimeUnit Unit for frame values, either in display rate or tick resolution
*/
	UFUNCTION(BlueprintCallable, Category = "Editor Scripting | Sequencer Tools | Control Rig", meta = (AICallable, AIAccessMode = "Write"))
	static UE_API void SetLocalControlRigBools(ULevelSequence* LevelSequence, UControlRig* ControlRig, FName ControlName, const TArray<FFrameNumber>& Frames,
		const TArray<bool> Values, EMovieSceneTimeUnit TimeUnit = EMovieSceneTimeUnit::DisplayRate);

	/**
	* Get ControlRig Control's integer value at a specific time
	* @param LevelSequence The LevelSequence focused in Sequencer; raises if a different sequence is focused
	* @param ControlRig The ControlRig
	* @param ControlName Name of the Control, should be a integer control
	* @param Frame Time to get the value
	* @param TimeUnit Unit for frame values, either in display rate or tick resolution
	* @return Returns Value at that time
	*/
	UFUNCTION(BlueprintCallable, Category = "Editor Scripting | Sequencer Tools | Control Rig", meta = (AICallable, AIAccessMode = "Read"))
	static UE_API int32 GetLocalControlRigInt(ULevelSequence* LevelSequence, UControlRig* ControlRig, FName ControlName, FFrameNumber Frame, 
		EMovieSceneTimeUnit TimeUnit = EMovieSceneTimeUnit::DisplayRate);

	/**
	* Get ControlRig Control's integer values at specific times
	* @param LevelSequence The LevelSequence focused in Sequencer; raises if a different sequence is focused
	* @param ControlRig The ControlRig
	* @param ControlName Name of the Control, should be a intteger control
	* @param Frames Times to get the values
	* @param TimeUnit Unit for frame values, either in display rate or tick resolution
	* @return Returns Values at those times
	*/
	UFUNCTION(BlueprintCallable, Category = "Editor Scripting | Sequencer Tools | Control Rig", meta = (AICallable, AIAccessMode = "Read"))
	static UE_API TArray<int32> GetLocalControlRigInts(ULevelSequence* LevelSequence, UControlRig* ControlRig, FName ControlName, const TArray<FFrameNumber>& Frames,
		EMovieSceneTimeUnit TimeUnit = EMovieSceneTimeUnit::DisplayRate);

	/**
	* Set ControlRig Control's int value at specific time
	* @param LevelSequence The LevelSequence to set the value in; it must be open and focused in Sequencer when bSetKey is true
	* @param ControlRig The ControlRig
	* @param ControlName Name of the Control, should be a int control
	* @param Frame Time to set the value
	* @param Value The value to set
	* @param TimeUnit Unit for frame values, either in display rate or tick resolution
	* @param bSetKey If True set a key (requires the sequence to be focused in Sequencer); if not just set the value
	*/
	UFUNCTION(BlueprintCallable, Category = "Editor Scripting | Sequencer Tools | Control Rig", meta = (AICallable, AIAccessMode = "Write"))
	static UE_API void SetLocalControlRigInt(ULevelSequence* LevelSequence, UControlRig* ControlRig, FName ControlName, FFrameNumber Frame, int32 Value,
		EMovieSceneTimeUnit TimeUnit = EMovieSceneTimeUnit::DisplayRate,bool bSetKey = true);


	/**
	* Set ControlRig Control's int values at specific times
	* @param LevelSequence The LevelSequence to key; it must be open and focused in Sequencer. Every value is keyed
	* @param ControlRig The ControlRig
	* @param ControlName Name of the Control, should be a int control
	* @param Frames Times to set the values
	* @param Values The values to set at those times; must have one value per frame
	* @param TimeUnit Unit for frame values, either in display rate or tick resolution
	*/
	UFUNCTION(BlueprintCallable, Category = "Editor Scripting | Sequencer Tools | Control Rig", meta = (AICallable, AIAccessMode = "Write"))
	static UE_API void SetLocalControlRigInts(ULevelSequence* LevelSequence, UControlRig* ControlRig, FName ControlName, const TArray<FFrameNumber>& Frames, const TArray<int32> Values,
		EMovieSceneTimeUnit TimeUnit = EMovieSceneTimeUnit::DisplayRate);

	/**
	* Get ControlRig Control's Vector2D value at a specific time
	* @param LevelSequence The LevelSequence focused in Sequencer; raises if a different sequence is focused
	* @param ControlRig The ControlRig
	* @param ControlName Name of the Control, should be a Vector2D control
	* @param Frame Time to get the value
	* @param TimeUnit Unit for frame values, either in display rate or tick resolution
	* @return Returns Value at that time
	*/
	UFUNCTION(BlueprintCallable, Category = "Editor Scripting | Sequencer Tools | Control Rig", meta = (AICallable, AIAccessMode = "Read"))
	static UE_API FVector2D GetLocalControlRigVector2D(ULevelSequence* LevelSequence, UControlRig* ControlRig, FName ControlName, FFrameNumber Frame,
		EMovieSceneTimeUnit TimeUnit = EMovieSceneTimeUnit::DisplayRate);

	/**
	* Get ControlRig Control's Vector2D values at specific times
	* @param LevelSequence The LevelSequence focused in Sequencer; raises if a different sequence is focused
	* @param ControlRig The ControlRig
	* @param ControlName Name of the Control, should be a Vector2D control
	* @param Frames Times to get the values
	* @param TimeUnit Unit for frame values, either in display rate or tick resolution
	* @return Returns Values at those times
	*/
	UFUNCTION(BlueprintCallable, Category = "Editor Scripting | Sequencer Tools | Control Rig", meta = (AICallable, AIAccessMode = "Read"))
	static UE_API TArray<FVector2D> GetLocalControlRigVector2Ds(ULevelSequence* LevelSequence, UControlRig* ControlRig, FName ControlName, const TArray<FFrameNumber>& Frames,
		EMovieSceneTimeUnit TimeUnit = EMovieSceneTimeUnit::DisplayRate);

	/**
	* Set ControlRig Control's Vector2D value at specific time
	* @param LevelSequence The LevelSequence to set the value in; it must be open and focused in Sequencer when bSetKey is true
	* @param ControlRig The ControlRig
	* @param ControlName Name of the Control, should be a Vector2D control
	* @param Frame Time to set the value
	* @param Value The value to set
	* @param TimeUnit Unit for frame values, either in display rate or tick resolution
	* @param bSetKey If True set a key (requires the sequence to be focused in Sequencer); if not just set the value
	*/
	UFUNCTION(BlueprintCallable, Category = "Editor Scripting | Sequencer Tools | Control Rig", meta = (AICallable, AIAccessMode = "Write"))
	static UE_API void SetLocalControlRigVector2D(ULevelSequence* LevelSequence, UControlRig* ControlRig, FName ControlName, FFrameNumber Frame, FVector2D Value,
		EMovieSceneTimeUnit TimeUnit = EMovieSceneTimeUnit::DisplayRate,bool bSetKey = true);


	/**
	* Set ControlRig Control's Vector2D values at specific times
	* @param LevelSequence The LevelSequence to key; it must be open and focused in Sequencer. Every value is keyed
	* @param ControlRig The ControlRig
	* @param ControlName Name of the Control, should be a Vector2D control
	* @param Frames Times to set the values
	* @param Values The values to set at those times; must have one value per frame
	* @param TimeUnit Unit for frame values, either in display rate or tick resolution
	*/
	UFUNCTION(BlueprintCallable, Category = "Editor Scripting | Sequencer Tools | Control Rig", meta = (AICallable, AIAccessMode = "Write"))
	static UE_API void SetLocalControlRigVector2Ds(ULevelSequence* LevelSequence, UControlRig* ControlRig, FName ControlName, const TArray<FFrameNumber>& Frames, const TArray<FVector2D> Values,
		EMovieSceneTimeUnit TimeUnit = EMovieSceneTimeUnit::DisplayRate);

	/**
	* Get ControlRig Control's Position value at a specific time
	* @param LevelSequence The LevelSequence focused in Sequencer; raises if a different sequence is focused
	* @param ControlRig The ControlRig
	* @param ControlName Name of the Control, should be a Position control
	* @param Frame Time to get the value
	* @param TimeUnit Unit for frame values, either in display rate or tick resolution
	* @return Returns Value at that time
	*/
	UFUNCTION(BlueprintCallable, Category = "Editor Scripting | Sequencer Tools | Control Rig", meta = (AICallable, AIAccessMode = "Read"))
	static UE_API FVector GetLocalControlRigPosition(ULevelSequence* LevelSequence, UControlRig* ControlRig, FName ControlName, FFrameNumber Frame,
		EMovieSceneTimeUnit TimeUnit = EMovieSceneTimeUnit::DisplayRate);

	/**
	* Get ControlRig Control's Position values at specific times
	* @param LevelSequence The LevelSequence focused in Sequencer; raises if a different sequence is focused
	* @param ControlRig The ControlRig
	* @param ControlName Name of the Control, should be a Position control
	* @param Frames Times to get the values
	* @param TimeUnit Unit for frame values, either in display rate or tick resolution
	* @return Returns Values at those times
	*/
	UFUNCTION(BlueprintCallable, Category = "Editor Scripting | Sequencer Tools | Control Rig", meta = (AICallable, AIAccessMode = "Read"))
	static UE_API TArray<FVector> GetLocalControlRigPositions(ULevelSequence* LevelSequence, UControlRig* ControlRig, FName ControlName, const TArray<FFrameNumber>& Frames,
		EMovieSceneTimeUnit TimeUnit = EMovieSceneTimeUnit::DisplayRate);

	/**
	* Set ControlRig Control's Position value at specific time
	* @param LevelSequence The LevelSequence to set the value in; it must be open and focused in Sequencer when bSetKey is true
	* @param ControlRig The ControlRig
	* @param ControlName Name of the Control, should be a Position control
	* @param Frame Time to set the value
	* @param Value The value to set
	* @param TimeUnit Unit for frame values, either in display rate or tick resolution
	* @param bSetKey If True set a key (requires the sequence to be focused in Sequencer); if not just set the value
	*/
	UFUNCTION(BlueprintCallable, Category = "Editor Scripting | Sequencer Tools | Control Rig", meta = (AICallable, AIAccessMode = "Write"))
	static UE_API void SetLocalControlRigPosition(ULevelSequence* LevelSequence, UControlRig* ControlRig, FName ControlName, FFrameNumber Frame, FVector Value,
		EMovieSceneTimeUnit TimeUnit = EMovieSceneTimeUnit::DisplayRate, bool bSetKey = true);

	/**
	* Set ControlRig Control's Position values at specific times
	* @param LevelSequence The LevelSequence to key; it must be open and focused in Sequencer. Every value is keyed
	* @param ControlRig The ControlRig
	* @param ControlName Name of the Control, should be a Position control
	* @param Frames Times to set the values
	* @param Values The values to set at those times; must have one value per frame
	* @param TimeUnit Unit for frame values, either in display rate or tick resolution
	*/
	UFUNCTION(BlueprintCallable, Category = "Editor Scripting | Sequencer Tools | Control Rig", meta = (AICallable, AIAccessMode = "Write"))
	static UE_API void SetLocalControlRigPositions(ULevelSequence* LevelSequence, UControlRig* ControlRig, FName ControlName, const TArray<FFrameNumber>& Frames, const TArray<FVector> Values,
		EMovieSceneTimeUnit TimeUnit = EMovieSceneTimeUnit::DisplayRate);

	/**
	* Get ControlRig Control's Rotator value at a specific time
	* @param LevelSequence The LevelSequence focused in Sequencer; raises if a different sequence is focused
	* @param ControlRig The ControlRig
	* @param ControlName Name of the Control, should be a Rotator control
	* @param Frame Time to get the value
	* @param TimeUnit Unit for frame values, either in display rate or tick resolution
	* @return Returns Value at that time
	*/
	UFUNCTION(BlueprintCallable, Category = "Editor Scripting | Sequencer Tools | Control Rig", meta = (AICallable, AIAccessMode = "Read"))
	static UE_API FRotator GetLocalControlRigRotator(ULevelSequence* LevelSequence, UControlRig* ControlRig, FName ControlName, FFrameNumber Frame,
		EMovieSceneTimeUnit TimeUnit = EMovieSceneTimeUnit::DisplayRate);

	/**
	* Get ControlRig Control's Rotator values at specific times
	* @param LevelSequence The LevelSequence focused in Sequencer; raises if a different sequence is focused
	* @param ControlRig The ControlRig
	* @param ControlName Name of the Control, should be a Rotator control
	* @param Frames Times to get the values
	* @param TimeUnit Unit for frame values, either in display rate or tick resolution
	* @return Returns Values at those times
	*/
	UFUNCTION(BlueprintCallable, Category = "Editor Scripting | Sequencer Tools | Control Rig", meta = (AICallable, AIAccessMode = "Read"))
	static UE_API TArray<FRotator> GetLocalControlRigRotators(ULevelSequence* LevelSequence, UControlRig* ControlRig, FName ControlName, const TArray<FFrameNumber>& Frames,
		EMovieSceneTimeUnit TimeUnit = EMovieSceneTimeUnit::DisplayRate);

	/**
	* Set ControlRig Control's Rotator value at specific time
	* @param LevelSequence The LevelSequence to set the value in; it must be open and focused in Sequencer when bSetKey is true
	* @param ControlRig The ControlRig
	* @param ControlName Name of the Control, should be a Rotator control
	* @param Frame Time to set the value
	* @param Value The value to set
	* @param TimeUnit Unit for frame values, either in display rate or tick resolution
	* @param bSetKey If True set a key (requires the sequence to be focused in Sequencer); if not just set the value
	*/
	UFUNCTION(BlueprintCallable, Category = "Editor Scripting | Sequencer Tools | Control Rig", meta = (AICallable, AIAccessMode = "Write"))
	static UE_API void SetLocalControlRigRotator(ULevelSequence* LevelSequence, UControlRig* ControlRig, FName ControlName, FFrameNumber Frame, FRotator Value, 
		EMovieSceneTimeUnit TimeUnit = EMovieSceneTimeUnit::DisplayRate, bool bSetKey = true);

	/**
	* Set ControlRig Control's Rotator values at specific times
	* @param LevelSequence The LevelSequence to key; it must be open and focused in Sequencer. Every value is keyed
	* @param ControlRig The ControlRig
	* @param ControlName Name of the Control, should be a Rotator control
	* @param Frames Times to set the values
	* @param Values The values to set at those times; must have one value per frame
	* @param TimeUnit Unit for frame values, either in display rate or tick resolution
	*/
	UFUNCTION(BlueprintCallable, Category = "Editor Scripting | Sequencer Tools | Control Rig", meta = (AICallable, AIAccessMode = "Write"))
	static UE_API void SetLocalControlRigRotators(ULevelSequence* LevelSequence, UControlRig* ControlRig, FName ControlName, const TArray<FFrameNumber>& Frames, const TArray<FRotator> Values,
		EMovieSceneTimeUnit TimeUnit = EMovieSceneTimeUnit::DisplayRate);

	/**
	* Get ControlRig Control's Scale value at a specific time
	* @param LevelSequence The LevelSequence focused in Sequencer; raises if a different sequence is focused
	* @param ControlRig The ControlRig
	* @param ControlName Name of the Control, should be a Scale control
	* @param Frame Time to get the value
	* @param TimeUnit Unit for frame values, either in display rate or tick resolution
	* @return Returns Value at that time
	*/
	UFUNCTION(BlueprintCallable, Category = "Editor Scripting | Sequencer Tools | Control Rig", meta = (AICallable, AIAccessMode = "Read"))
	static UE_API FVector GetLocalControlRigScale(ULevelSequence* LevelSequence, UControlRig* ControlRig, FName ControlName, FFrameNumber Frame,
		EMovieSceneTimeUnit TimeUnit = EMovieSceneTimeUnit::DisplayRate);

	/**
	* Get ControlRig Control's Scale values at specific times
	* @param LevelSequence The LevelSequence focused in Sequencer; raises if a different sequence is focused
	* @param ControlRig The ControlRig
	* @param ControlName Name of the Control, should be a Scale control
	* @param Frames Times to get the values
	* @param TimeUnit Unit for frame values, either in display rate or tick resolution
	* @return Returns Values at those times
	*/
	UFUNCTION(BlueprintCallable, Category = "Editor Scripting | Sequencer Tools | Control Rig", meta = (AICallable, AIAccessMode = "Read"))
	static UE_API TArray<FVector> GetLocalControlRigScales(ULevelSequence* LevelSequence, UControlRig* ControlRig, FName ControlName, const TArray<FFrameNumber>& Frames,
		EMovieSceneTimeUnit TimeUnit = EMovieSceneTimeUnit::DisplayRate);

	/**
	* Set ControlRig Control's Scale value at specific time
	* @param LevelSequence The LevelSequence to set the value in; it must be open and focused in Sequencer when bSetKey is true
	* @param ControlRig The ControlRig
	* @param ControlName Name of the Control, should be a Scale control
	* @param Frame Time to set the value
	* @param Value The value to set
	* @param TimeUnit Unit for frame values, either in display rate or tick resolution
	* @param bSetKey If True set a key (requires the sequence to be focused in Sequencer); if not just set the value
*/
	UFUNCTION(BlueprintCallable, Category = "Editor Scripting | Sequencer Tools | Control Rig", meta = (AICallable, AIAccessMode = "Write"))
	static UE_API void SetLocalControlRigScale(ULevelSequence* LevelSequence, UControlRig* ControlRig, FName ControlName, FFrameNumber Frame, FVector Value, 
		EMovieSceneTimeUnit TimeUnit = EMovieSceneTimeUnit::DisplayRate, bool bSetKey = true);

	/**
	* Set ControlRig Control's Scale values at specific times
	* @param LevelSequence The LevelSequence to key; it must be open and focused in Sequencer. Every value is keyed
	* @param ControlRig The ControlRig
	* @param ControlName Name of the Control, should be a Scale control
	* @param Frames Times to set the values
	* @param Values The values to set at those times; must have one value per frame
	* @param TimeUnit Unit for frame values, either in display rate or tick resolution
	*/
	UFUNCTION(BlueprintCallable, Category = "Editor Scripting | Sequencer Tools | Control Rig", meta = (AICallable, AIAccessMode = "Write"))
	static UE_API void SetLocalControlRigScales(ULevelSequence* LevelSequence, UControlRig* ControlRig, FName ControlName, const TArray<FFrameNumber>& Frames, const TArray<FVector> Values,
		EMovieSceneTimeUnit TimeUnit = EMovieSceneTimeUnit::DisplayRate);


	/**
	* Get ControlRig Control's EulerTransform value at a specific time
	* @param LevelSequence The LevelSequence focused in Sequencer; raises if a different sequence is focused
	* @param ControlRig The ControlRig
	* @param ControlName Name of the Control, should be a EulerTransfom control
	* @param Frame Time to get the value
	* @param TimeUnit Unit for frame values, either in display rate or tick resolution
	* @return Returns Value at that time
	*/
	UFUNCTION(BlueprintCallable, Category = "Editor Scripting | Sequencer Tools | Control Rig", meta = (AICallable, AIAccessMode = "Read"))
	static UE_API FEulerTransform GetLocalControlRigEulerTransform(ULevelSequence* LevelSequence, UControlRig* ControlRig, FName ControlName, FFrameNumber Frame,
		EMovieSceneTimeUnit TimeUnit = EMovieSceneTimeUnit::DisplayRate);

	/**
	* Get ControlRig Control's EulerTransform values at specific times
	* @param LevelSequence The LevelSequence focused in Sequencer; raises if a different sequence is focused
	* @param ControlRig The ControlRig
	* @param ControlName Name of the Control, should be a EulerTransform control
	* @param Frames Times to get the values
	* @param TimeUnit Unit for frame values, either in display rate or tick resolution
	* @return Returns Values at those times
	*/
	UFUNCTION(BlueprintCallable, Category = "Editor Scripting | Sequencer Tools | Control Rig", meta = (AICallable, AIAccessMode = "Read"))
	static UE_API TArray<FEulerTransform> GetLocalControlRigEulerTransforms(ULevelSequence* LevelSequence, UControlRig* ControlRig, FName ControlName, const TArray<FFrameNumber>& Frames,
		EMovieSceneTimeUnit TimeUnit = EMovieSceneTimeUnit::DisplayRate);

	/**
	* Set ControlRig Control's EulerTransform value at specific time
	* @param LevelSequence The LevelSequence to set the value in; it must be open and focused in Sequencer when bSetKey is true
	* @param ControlRig The ControlRig
	* @param ControlName Name of the Control, should be a EulerTransform control
	* @param Frame Time to set the value
	* @param Value The value to set
	* @param TimeUnit Unit for frame values, either in display rate or tick resolution
	* @param bSetKey If True set a key (requires the sequence to be focused in Sequencer); if not just set the value
	*/
	UFUNCTION(BlueprintCallable, Category = "Editor Scripting | Sequencer Tools | Control Rig", meta = (AICallable, AIAccessMode = "Write"))
	static UE_API void SetLocalControlRigEulerTransform(ULevelSequence* LevelSequence, UControlRig* ControlRig, FName ControlName, FFrameNumber Frame, FEulerTransform Value,
		EMovieSceneTimeUnit TimeUnit = EMovieSceneTimeUnit::DisplayRate, bool bSetKey = true);

	/**
	* Set ControlRig Control's EulerTransform values at specific times
	* @param LevelSequence The LevelSequence to key; it must be open and focused in Sequencer. Every value is keyed
	* @param ControlRig The ControlRig
	* @param ControlName Name of the Control, should be a EulerTransform control
	* @param Frames Times to set the values
	* @param Values The values to set at those times; must have one value per frame
	* @param TimeUnit Unit for frame values, either in display rate or tick resolution
	*/
	UFUNCTION(BlueprintCallable, Category = "Editor Scripting | Sequencer Tools | Control Rig", meta = (AICallable, AIAccessMode = "Write"))
	static UE_API void SetLocalControlRigEulerTransforms(ULevelSequence* LevelSequence, UControlRig* ControlRig, FName ControlName, const TArray<FFrameNumber>& Frames, const TArray<FEulerTransform> Values,
		EMovieSceneTimeUnit TimeUnit = EMovieSceneTimeUnit::DisplayRate);

	/**
	* Get ControlRig Control's TransformNoScale value at a specific time
	* @param LevelSequence The LevelSequence focused in Sequencer; raises if a different sequence is focused
	* @param ControlRig The ControlRig
	* @param ControlName Name of the Control, should be a TransformNoScale control
	* @param Frame Time to get the value
	* @param TimeUnit Unit for frame values, either in display rate or tick resolution
	* @return Returns Value at that time
	*/
	UFUNCTION(BlueprintCallable, Category = "Editor Scripting | Sequencer Tools | Control Rig", meta = (AICallable, AIAccessMode = "Read"))
	static UE_API FTransformNoScale GetLocalControlRigTransformNoScale(ULevelSequence* LevelSequence, UControlRig* ControlRig, FName ControlName, FFrameNumber Frame,
		EMovieSceneTimeUnit TimeUnit = EMovieSceneTimeUnit::DisplayRate);

	/**
	* Get ControlRig Control's TransformNoScale values at specific times
	* @param LevelSequence The LevelSequence focused in Sequencer; raises if a different sequence is focused
	* @param ControlRig The ControlRig
	* @param ControlName Name of the Control, should be a TransformNoScale control
	* @param Frames Times to get the values
	* @param TimeUnit Unit for frame values, either in display rate or tick resolution
	* @return Returns Values at those times
	*/
	UFUNCTION(BlueprintCallable, Category = "Editor Scripting | Sequencer Tools | Control Rig", meta = (AICallable, AIAccessMode = "Read"))
	static UE_API TArray<FTransformNoScale> GetLocalControlRigTransformNoScales(ULevelSequence* LevelSequence, UControlRig* ControlRig, FName ControlName, const TArray<FFrameNumber>& Frames,
		EMovieSceneTimeUnit TimeUnit = EMovieSceneTimeUnit::DisplayRate);

	/**
	* Set ControlRig Control's TransformNoScale value at specific time
	* @param LevelSequence The LevelSequence to set the value in; it must be open and focused in Sequencer when bSetKey is true
	* @param ControlRig The ControlRig
	* @param ControlName Name of the Control, should be a TransformNoScale control
	* @param Frame Time to set the value
	* @param Value The value to set
	* @param TimeUnit Unit for frame values, either in display rate or tick resolution
	* @param bSetKey If True set a key (requires the sequence to be focused in Sequencer); if not just set the value
	*/
	UFUNCTION(BlueprintCallable, Category = "Editor Scripting | Sequencer Tools | Control Rig", meta = (AICallable, AIAccessMode = "Write"))
	static UE_API void SetLocalControlRigTransformNoScale(ULevelSequence* LevelSequence, UControlRig* ControlRig, FName ControlName, FFrameNumber Frame, FTransformNoScale Value, 
		EMovieSceneTimeUnit TimeUnit = EMovieSceneTimeUnit::DisplayRate, bool bSetKey = true);

	/**
	* Set ControlRig Control's TransformNoScale values at specific times
	* @param LevelSequence The LevelSequence to key; it must be open and focused in Sequencer. Every value is keyed
	* @param ControlRig The ControlRig
	* @param ControlName Name of the Control, should be a TransformNoScale control
	* @param Frames Times to set the values
	* @param Values The values to set at those times; must have one value per frame
	* @param TimeUnit Unit for frame values, either in display rate or tick resolution
	*/
	UFUNCTION(BlueprintCallable, Category = "Editor Scripting | Sequencer Tools | Control Rig", meta = (AICallable, AIAccessMode = "Write"))
	static UE_API void SetLocalControlRigTransformNoScales(ULevelSequence* LevelSequence, UControlRig* ControlRig, FName ControlName, const TArray<FFrameNumber>& Frames, const TArray<FTransformNoScale> Values,
		EMovieSceneTimeUnit TimeUnit = EMovieSceneTimeUnit::DisplayRate);

	/**
	* Get ControlRig Control's Transform value at a specific time
	* @param LevelSequence The LevelSequence focused in Sequencer; raises if a different sequence is focused
	* @param ControlRig The ControlRig
	* @param ControlName Name of the Control, should be a Transform control
	* @param Frame Time to get the value
	* @param TimeUnit Unit for frame values, either in display rate or tick resolution
	* @return Returns Value at that time
	*/
	UFUNCTION(BlueprintCallable, Category = "Editor Scripting | Sequencer Tools | Control Rig", meta = (AICallable, AIAccessMode = "Read"))
	static UE_API FTransform GetLocalControlRigTransform(ULevelSequence* LevelSequence, UControlRig* ControlRig, FName ControlName, FFrameNumber Frame, 
		EMovieSceneTimeUnit TimeUnit = EMovieSceneTimeUnit::DisplayRate);

	/**
	* Get ControlRig Control's Transform values at specific times
	* @param LevelSequence The LevelSequence focused in Sequencer; raises if a different sequence is focused
	* @param ControlRig The ControlRig
	* @param ControlName Name of the Control, should be a Transform control
	* @param Frames Times to get the values
	* @param TimeUnit Unit for frame values, either in display rate or tick resolution
	* @return Returns Values at those times
	*/
	UFUNCTION(BlueprintCallable, Category = "Editor Scripting | Sequencer Tools | Control Rig", meta = (AICallable, AIAccessMode = "Read"))
	static UE_API TArray<FTransform> GetLocalControlRigTransforms(ULevelSequence* LevelSequence, UControlRig* ControlRig, FName ControlName, const TArray<FFrameNumber>& Frames,
		EMovieSceneTimeUnit TimeUnit = EMovieSceneTimeUnit::DisplayRate);

	/**
	* Set ControlRig Control's Transform value at specific time
	* @param LevelSequence The LevelSequence to set the value in; it must be open and focused in Sequencer when bSetKey is true
	* @param ControlRig The ControlRig
	* @param ControlName Name of the Control, should be a Transform control
	* @param Frame Time to set the value
	* @param Value The value to set 
	* @param TimeUnit Unit for frame values, either in display rate or tick resolution
	* @param bSetKey If True set a key (requires the sequence to be focused in Sequencer); if not just set the value
	*/
	UFUNCTION(BlueprintCallable, Category = "Editor Scripting | Sequencer Tools | Control Rig", meta = (AICallable, AIAccessMode = "Write"))
	static UE_API void SetLocalControlRigTransform(ULevelSequence* LevelSequence, UControlRig* ControlRig, FName ControlName, FFrameNumber Frame, FTransform Value, 
		EMovieSceneTimeUnit TimeUnit = EMovieSceneTimeUnit::DisplayRate, bool bSetKey = true);

	/**
	* Set ControlRig Control's Transform values at specific times
	* @param LevelSequence The LevelSequence to key; it must be open and focused in Sequencer. Every value is keyed
	* @param ControlRig The ControlRig
	* @param ControlName Name of the Control, should be a Transform control
	* @param Frames Times to set the values
	* @param Values The values to set at those times; must have one value per frame
	* @param TimeUnit Unit for frame values, either in display rate or tick resolution
	*/
	UFUNCTION(BlueprintCallable, Category = "Editor Scripting | Sequencer Tools | Control Rig", meta = (AICallable, AIAccessMode = "Write"))
	static UE_API void SetLocalControlRigTransforms(ULevelSequence* LevelSequence, UControlRig* ControlRig, FName ControlName, const TArray<FFrameNumber>& Frames, const TArray<FTransform> Values,
		EMovieSceneTimeUnit TimeUnit = EMovieSceneTimeUnit::DisplayRate);

	/**
	 * Import FBX animation onto a control rig with the specified track and section.
	 *
	 * @param World Unused
	 * @param InSequence Sequence that owns the track
	 * @param InTrack Track to import onto
	 * @param InSection Section to import onto, may be null in which case we use the track's section to key
	 * @param SelectedControlRigNames  List of selected control rig names. Will use them if  ImportFBXControlRigSettings->bImportOntoSelectedControls is true
	 * @param ImportFBXControlRigSettings Settings to control import.
	 * @param ImportFilename Path of the existing FBX file to read
	 * @return True if the animation was imported
	 */
	UFUNCTION(BlueprintCallable, Category = "Editor Scripting | Sequencer Tools | FBX", meta = (AICallable, AIAccessMode = "Write"))
	static UE_API bool ImportFBXToControlRigTrack(UWorld* World, ULevelSequence* InSequence, UMovieSceneControlRigParameterTrack* InTrack, UMovieSceneControlRigParameterSection* InSection,
			const TArray<FString>& SelectedControlRigNames,
			UMovieSceneUserImportFBXControlRigSettings* ImportFBXControlRigSettings,
			const FString& ImportFilename);

	/**
	 * Export the given Control Rig section's animation to an FBX file. Hidden from restricted (UEFN) AI hosts.
	 * @param Sequence Sequence that owns the section
	 * @param Section The Control Rig section to export; only selected controls are exported when the track has a selection
	 * @param ExportFBXControlRigSettings Export settings, including the output file name
	 * @return True if the file was written
	 */
	UFUNCTION(BlueprintCallable, Category = "Editor Scripting | Sequencer Tools | FBX", meta = (AICallable, AIAccessMode = "Write"))
	static UE_API bool ExportFBXFromControlRigSection(ULevelSequence* Sequence, const UMovieSceneControlRigParameterSection* Section,
	                                    const UMovieSceneUserExportFBXControlRigSettings* ExportFBXControlRigSettings);

	/**
	 * Collapse and bake all sections and layers on a control rig track to just one section, over the focused sequence's playback range.
	 *
	 * @param InSequence Unused; the track is collapsed in the sequence open in Sequencer
	 * @param InTrack Track for layers to collapse
	 * @param bKeyReduce If true do key reduction based upon Tolerance, if false don't
	 * @param Tolerance If reducing keys, tolerance about which keys will be removed, smaller tolerance, more keys usually.
	 * @return True if the track was collapsed
	 */
	UFUNCTION(BlueprintCallable, Category = "Editor Scripting | Sequencer Tools | Control Rig", meta = (AICallable, AIAccessMode = "Write"))
	static UE_API bool CollapseControlRigAnimLayers(ULevelSequence* InSequence,UMovieSceneControlRigParameterTrack* InTrack, bool bKeyReduce = false, float Tolerance = 0.001f);

	/**
	 * Collapse and bake all sections and layers on a control rig track to just one section using passed in settings.
	 *
	 * @param InSequence Unused; the track is collapsed in the sequence open in Sequencer
	 * @param InTrack Track for layers to collapse
	 * @param InSettings Settings that determine how to collapse; frames are in tick resolution
	 * @return True if the track was collapsed
	 */
	UFUNCTION(BlueprintCallable, Category = "Editor Scripting | Sequencer Tools | Control Rig", meta = (AICallable, AIAccessMode = "Write"))
	static UE_API bool CollapseControlRigAnimLayersWithSettings(ULevelSequence* InSequence, UMovieSceneControlRigParameterTrack* InTrack, const FBakingAnimationKeySettings& InSettings);

	/**
	 * Remove the time warp from a section
	 *
	 * @param InSection Section to remove time warp from; it must have a time warp
	 * @return True if the time warp was removed
	 */
	UFUNCTION(BlueprintCallable, Category = "Editor Scripting | Sequencer Tools | Control Rig", meta = (AICallable, AIAccessMode = "Write"))
	static UE_API bool DeleteTimeWarp(UMovieSceneControlRigParameterSection* InSection);

	/**
	 * Bake a section's time warp into its keys and remove the time warp
	 *
	 * @param InSection Section to bake time warp from; it must have a time warp
	 * @return True if the time warp was baked
	 */
	UFUNCTION(BlueprintCallable, Category = "Editor Scripting | Sequencer Tools | Control Rig", meta = (AICallable, AIAccessMode = "Write"))
	static UE_API bool BakeTimeWarp(UMovieSceneControlRigParameterSection* InSection);

	/**
	 * Get the space channel for the specified control rig and control name. Spaces always live on the first section.
	 * By default this adds a space channel to the section if the control has none.
	 * Keys added through the returned channel are not compensated; use SetControlRigSpace for compensated space switches.
	 *
	 * @param InSequence Sequence that has the Control Rig's track
	 * @param InControlRig ControlRig with the Control
	 * @param InControlName Name of control to have space channel
	 * @param bCreateIfNeeded Create the channel if it doesn't exist
	 * @return The space channel, or null if the control has none and bCreateIfNeeded is false
	 */
	UFUNCTION(BlueprintCallable, Category = "Editor Scripting | Sequencer Tools | Control Rig", meta = (AICallable, AIAccessMode = "Write"))
	static UE_API UMovieSceneScriptingChannel* GetSpaceChannel(UMovieSceneSequence* InSequence, UControlRig* InControlRig, FName InControlName, bool bCreateIfNeeded = true);

	/** Get the key that names a control's default parent, for use as a space in SetControlRigSpace. */
	UFUNCTION(BlueprintCallable, Category = "Editor Scripting | Sequencer Tools | Control Rig", meta = (AICallable, AIAccessMode = "Read"))
	static UE_API FRigElementKey GetDefaultParentKey();

	/** Get the key that names world space, for use as a space in SetControlRigSpace. */
	UFUNCTION(BlueprintCallable, Category = "Editor Scripting | Sequencer Tools | Control Rig", meta = (AICallable, AIAccessMode = "Read"))
	static UE_API FRigElementKey GetWorldSpaceReferenceKey();

	/**
	 * Key the Control Rig Space for the Control at the specified time, compensating so the control keeps its world transform.
	 * If the control has no space channel and the space is its current parent, nothing is keyed.
	 *
	 * @param InSequence Sequence to set the space
	 * @param InControlRig ControlRig with the Control
	 * @param InControlName The name of the Control
	 * @param InSpaceKey  The new space for the Control: another element, GetDefaultParentKey, or GetWorldSpaceReferenceKey
	 * @param InTime Time to change the space.
	 * @param TimeUnit Unit for the InTime, either in display rate or tick resolution
	 * @return True if the space was keyed or already current
	 */
	UFUNCTION(BlueprintCallable, Category = "Editor Scripting | Sequencer Tools | Control Rig", meta = (AICallable, AIAccessMode = "Write"))
	static UE_API bool SetControlRigSpace(ULevelSequence* InSequence, UControlRig* InControlRig, FName InControlName, const FRigElementKey& InSpaceKey, FFrameNumber InTime,  EMovieSceneTimeUnit TimeUnit = EMovieSceneTimeUnit::DisplayRate);

	/** Bake specified Control Rig Controls to a specified Space based upon the current settings. Every control needs a space channel.
	* @param InSequence Unused; the bake uses the sequence open in Sequencer
	* @param InControlRig ControlRig to bake
	* @param InControlNames The name of the Controls to bake
	* @param InSettings  The settings for the bake, e.g, how long to bake, to key reduce etc.
	* @param TimeUnit Unit for the start and end times in the InSettings parameter.
	* @return True once the controls were baked
	*/
	UFUNCTION(BlueprintCallable, Category = "Editor Scripting | Sequencer Tools | Control Rig", meta = (AICallable, AIAccessMode = "Write"))
	static UE_API bool BakeControlRigSpace(ULevelSequence* InSequence, UControlRig* InControlRig, const TArray<FName>& InControlNames, FRigSpacePickerBakeSettings InSettings, EMovieSceneTimeUnit TimeUnit = EMovieSceneTimeUnit::DisplayRate);
	
	/** Perform compensation for any spaces at the specified time for the specified control rig
	* @param InControlRig Control Rig to compensate
	* @param InTime  The time to look for a space key to compensate
	* @param TimeUnit Unit for the InTime
	* @return True once compensation ran
	*/
	UFUNCTION(BlueprintCallable, Category = "Editor Scripting | Sequencer Tools | Control Rig", meta = (AICallable, AIAccessMode = "Write"))
	static UE_API bool SpaceCompensate(UControlRig* InControlRig, FFrameNumber InTime, EMovieSceneTimeUnit TimeUnit = EMovieSceneTimeUnit::DisplayRate);

	/** Perform compensation for all spaces for the specified control rig
	* @param InControlRig Control Rig to compensate
	* @return Will return false if function fails
	*/
	static UE_API bool SpaceCompensateAll(UControlRig* InControlRig);

	/** Delete the Control Rig Space Key for the Control at the specified time. This will delete any attached Control Rig keys at this time and will perform any needed compensation to the new space.
	*
	* @param InSequence Sequence to set the space
	* @param InControlRig ControlRig with the Control
	* @param InControlName The name of the Control
	* @param InTime Time to delete the space.
	* @param TimeUnit Unit for the InTime, either in display rate or tick resolution
	* @return Will return false if function fails,  for example if there is no key at this time it will fail.
	*/
	UFUNCTION(BlueprintCallable, Category = "Editor Scripting | Sequencer Tools | Control Rig", meta = (AICallable, AIAccessMode = "Write"))
	static UE_API bool DeleteControlRigSpace(ULevelSequence* InSequence, UControlRig* InControlRig, FName InControlName, FFrameNumber InTime, EMovieSceneTimeUnit TimeUnit = EMovieSceneTimeUnit::DisplayRate);

	/** Move the Control Rig Space Key for the Control at the specified time to the new time. This will also move any Control Rig keys at this space switch boundary.
	*
	* @param InSequence Sequence to set the space
	* @param InControlRig ControlRig with the Control
	* @param InControlName The name of the Control
	* @param InTime Original time of the space key
	* @param InNewTime New time for the space key
	* @param TimeUnit Unit for the time params, either in display rate or tick resolution
	* @return Will return false if function fails, for example if there is no key at this time it will fail, or if the new time is invalid it could fail also
	*/
	UFUNCTION(BlueprintCallable, Category = "Editor Scripting | Sequencer Tools | Control Rig", meta = (AICallable, AIAccessMode = "Write"))
	static UE_API bool MoveControlRigSpace(ULevelSequence* InSequence, UControlRig* InControlRig, FName InControlName, FFrameNumber InTime, FFrameNumber InNewTime, EMovieSceneTimeUnit TimeUnit = EMovieSceneTimeUnit::DisplayRate);

	/** Replace the Control Rig on the track with a new Control Rig. Note it will now be owned by the track
	* @param InControlRigTrack ControlRigTrack to replace
	* @param NewControlRig ControlRig to put on track
	* @return Return true if the function succeeds, false if it doesn't 
	*/
	UFUNCTION(BlueprintCallable, Category = "Editor Scripting | Sequencer Tools | Control Rig", meta = (AICallable, AIAccessMode = "Write"))
	static UE_API bool ReplaceControlRig(UMovieSceneTrack* InControlRigTrack, UControlRig* NewControlRig);

	/** Rename the Control Rig Channels in Sequencer to the specified new control names, which should be present on the Control Rig
	* @param InSequence Sequence to rename controls
	* @param InControlRig ControlRig to rename controls
	* @param InOldControlNames The name of the old Control Rig Control Channels to change. Will be replaced by the corresponding name in the InNewControlNames array
	* @param InNewControlNames  The name of the new Control Rig Channels
	* @return Return true if the function succeeds, false if it doesn't which can happen if the name arrays don't match in size or any of the new Control Names aren't valid
	*/
	UFUNCTION(BlueprintCallable, Category = "Editor Scripting | Sequencer Tools | Control Rig", meta = (AICallable, AIAccessMode = "Write"))
	static UE_API bool RenameControlRigControlChannels(ULevelSequence* InSequence, UControlRig* InControlRig, const TArray<FName>& InOldControlNames, const TArray<FName>& InNewControlNames);

	/** Whether the section animates the given control (true) or has it masked out (false). */
	UFUNCTION(BlueprintPure, Category = "Editor Scripting | Sequencer Tools | Control Rig", meta = (AICallable, AIAccessMode = "Read"))
	static UE_API bool GetControlsMask(UMovieSceneSection* InSection, FName ControlName);

	/** Set whether the section animates the given controls (bVisible true) or masks them out (false). */
	UFUNCTION(BlueprintCallable, Category = "Editor Scripting | Sequencer Tools | Control Rig", meta = (AICallable, AIAccessMode = "Write"))
	static UE_API void SetControlsMask(UMovieSceneSection* InSection, const TArray<FName>& ControlNames, bool bVisible);

	/** Clear the Control Rig control selection. Requires Animation Mode to be active. */
	UFUNCTION(BlueprintCallable, Category = "Editor Scripting | Sequencer Tools | Control Rig", meta = (AICallable, AIAccessMode = "Write"))
	static UE_API void ClearSelection();

	/** Frame the viewport on the selected controls. Requires Animation Mode to be active. */
	UFUNCTION(BlueprintCallable, Category = "Editor Scripting | Sequencer Tools | Control Rig", meta = (AICallable, AIAccessMode = "Write"))
	static UE_API void FrameSelection();

	/** Replace the selection with the mirrored counterparts of the selected controls. Requires Animation Mode to be active. */
	UFUNCTION(BlueprintCallable, Category = "Editor Scripting | Sequencer Tools | Control Rig", meta = (AICallable, AIAccessMode = "Write"))
	static UE_API void SelectMirroredControls();

	/** Add the mirrored counterparts of the selected controls to the selection. Requires Animation Mode to be active. */
	UFUNCTION(BlueprintCallable, Category = "Editor Scripting | Sequencer Tools | Control Rig", meta = (AICallable, AIAccessMode = "Write"))
	static UE_API void AddMirroredControlsToSelection();

	/** Set the selected controls to the mirror of their counterparts' pose. Requires Animation Mode to be active. */
	UFUNCTION(BlueprintCallable, Category = "Editor Scripting | Sequencer Tools | Control Rig", meta = (AICallable, AIAccessMode = "Write"))
	static UE_API void MirrorSelectedControls();

	/** Set the unselected counterparts to the mirror of the selected controls' pose. Requires Animation Mode to be active. */
	UFUNCTION(BlueprintCallable, Category = "Editor Scripting | Sequencer Tools | Control Rig", meta = (AICallable, AIAccessMode = "Write"))
	static UE_API void MirrorUnselectedControls();

	/** Reset Transforms to default values, usually zero values but which may not be zero if initial values are present.
	Applies at the current time only. Requires Animation Mode to be active.
	@param bSelectionOnly Only onto rigs with selected controls
	@param bIncludeChannels Include channels in addition to parent controls
	*/
	UFUNCTION(BlueprintCallable, Category = "Editor Scripting | Sequencer Tools | Control Rig", meta = (AICallable, AIAccessMode = "Write"))
	static UE_API void ZeroTransforms(bool bSelectionOnly, bool bIncludeChannels);

	/** Invert Input Pose, this will set layered controls rigs to default pose, for non-layered same as ZeroTransforms.
	Requires Animation Mode to be active.
	@param bSelectionOnly Only onto rigs with selected controls
	@param bIncludeChannels Include channels in addition to parent controls
	*/
	UFUNCTION(BlueprintCallable, Category = "Editor Scripting | Sequencer Tools | Control Rig", meta = (AICallable, AIAccessMode = "Write"))
	static UE_API void InvertInputPose(bool bSelectionOnly, bool bIncludeChannels);

	/** Opens the Control Rig Pose Library panel. Requires Animation Mode to be active. */
	UFUNCTION(BlueprintCallable, Category = "Editor Scripting | Sequencer Tools | Control Rig", meta = (AICallable, AIAccessMode = "Write"))
	static UE_API void OpenPoseLibraryTab();

	/** Closes the Control Rig Pose Library panel. Requires Animation Mode to be active. */
	UFUNCTION(BlueprintCallable, Category = "Editor Scripting | Sequencer Tools | Control Rig", meta = (AICallable, AIAccessMode = "Write"))
	static UE_API void ClosePoseLibraryTab();

	/**
	* Key the controls on the section at the current Sequencer time, using the values their channels evaluate to at that time
	* @param InSection The Control Rig section to key
	* @param ControlNames The controls to key; every name must exist on the section's Control Rig
	*/
	UFUNCTION(BlueprintCallable, Category = "Editor Scripting | Sequencer Tools | Control Rig", meta = (AICallable, AIAccessMode = "Write"))
	static UE_API void KeyControls(UMovieSceneSection* InSection, const TArray<FName>& ControlNames);

	/**
	* Key the controls on the section at each of the specified times, using the values the section evaluates to at those times
	* @param InSection The Control Rig section to key
	* @param ControlNames The controls to key; every name must exist on the section's Control Rig
	* @param AtTimes The times to key
	* @param TimeUnit Unit for AtTimes, either in display rate or tick resolution
	*/
	UFUNCTION(BlueprintCallable, Category = "Editor Scripting | Sequencer Tools | Control Rig", meta = (AICallable, AIAccessMode = "Write"))
	static UE_API void KeyControlsAtFrames(UMovieSceneSection* InSection, const TArray<FName>& ControlNames , const TArray<FFrameNumber>& AtTimes, EMovieSceneTimeUnit TimeUnit = EMovieSceneTimeUnit::DisplayRate);

	/** Unmask every control on the section so all of them are animated. */
	UFUNCTION(BlueprintCallable, Category = "Editor Scripting | Sequencer Tools | Control Rig", meta = (AICallable, AIAccessMode = "Write"))
	static UE_API void ShowAllControls(UMovieSceneSection* InSection);

	/** Mask out every control on the section so none of them are animated. */
	UFUNCTION(BlueprintCallable, Category = "Editor Scripting | Sequencer Tools | Control Rig", meta = (AICallable, AIAccessMode = "Write"))
	static UE_API void HideAllControls(UMovieSceneSection* InSection);

	/** Set the Control Rig track's priority order; tracks with a higher priority evaluate first. */
	UFUNCTION(BlueprintCallable, Category = "Editor Scripting | Sequencer Tools | Control Rig", meta = (AICallable, AIAccessMode = "Write"))
	static UE_API void SetControlRigPriorityOrder(UMovieSceneTrack* InTrack,int32 PriorityOrder);

	/** Get the Control Rig track's priority order; tracks with a higher priority evaluate first. */
	UFUNCTION(BlueprintCallable, Category = "Editor Scripting | Sequencer Tools | Control Rig", meta = (AICallable, AIAccessMode = "Read"))
	static UE_API int32 GetControlRigPriorityOrder(UMovieSceneTrack* InTrack);

	/**	Whether or not the control rig is an FK Control Rig.
	@param InControlRig Rig to test to see if FK Control Rig
	**/
	UFUNCTION(BlueprintCallable, Category = "Editor Scripting | Sequencer Tools | Control Rig", meta = (AICallable, AIAccessMode = "Read"))
	static UE_API bool IsFKControlRig(UControlRig* InControlRig);

	/**	Whether or not the control rig is an Layered Control Rig.
	@param InControlRig Rig to test to see if Layered Control Rig
	**/
	UFUNCTION(BlueprintCallable, Category = "Editor Scripting | Sequencer Tools | Control Rig", meta = (AICallable, AIAccessMode = "Read"))
	static UE_API bool IsLayeredControlRig(UControlRig* InControlRig);

	/**
	 * Mark the layered mode of a control rig on the color and display name of a track
	 * @param InTrack The track to modify the color and display name if necessary
	 */
	static UE_API bool MarkLayeredModeOnTrackDisplay(UMovieSceneControlRigParameterTrack* InTrack);

	/**
	 * Convert the control rig track into absolute or layered rig. This is destructive: non-FK rigs reset their control values and
	 * every section clears its animation and is recreated, and the track is renamed to the rig's class name.
	 * Converting to layered requires a backwards solve event unless the rig is an FK rig.
	 *
	 * @param InTrack Control rig track to convert
	 * @param bSetIsLayered Convert to layered rig if true, or absolute if false
	 * @return True if the track was converted
	 */
	UFUNCTION(BlueprintCallable, Category = "Editor Scripting | Sequencer Tools | Control Rig", meta = (AICallable, AIAccessMode = "Write"))
	static UE_API bool SetControlRigLayeredMode(UMovieSceneControlRigParameterTrack* InTrack, bool bSetIsLayered);

	/**	Get FKControlRig Apply Mode. The rig must be an FK Control Rig.
	@param InControlRig Rig to test
	@return The EControlRigFKRigExecuteMode mode it is in, either Replace,Additive or Direct
	**/
	UFUNCTION(BlueprintCallable, Category = "Editor Scripting | Sequencer Tools | Control Rig", meta = (AICallable, AIAccessMode = "Read"))
	static UE_API EControlRigFKRigExecuteMode  GetFKControlRigApplyMode(UControlRig* InControlRig);

	/**	Set the FK Control Rig to apply mode
	@param InControlRig Rig to set 
	@param InApplyMode Set the EControlRigFKRigExecuteMode mode (Replace, Additive or Direct)
	@return True if the mode was set; only FK Control Rigs support apply modes
	**/
	UFUNCTION(BlueprintCallable, Category = "Editor Scripting | Sequencer Tools | Control Rig", meta = (AICallable, AIAccessMode = "Write"))
	static UE_API bool SetControlRigApplyMode(UControlRig* InControlRig, EControlRigFKRigExecuteMode InApplyMode);

	/**
	 * Recreate a control rig track with new settings
	 *
	 * @param InTrack Track to recreate Control Rig
	 * @param InSettingsToOverride Map of public variable name and value strings that should be applied to the rig.
	 * @return True if the rig was recreated
	 */
	UFUNCTION(BlueprintCallable, Category = "Editor Scripting | Sequencer Tools | Control Rig", meta = (AICallable, AIAccessMode = "Write"))
	static UE_API bool RecreateControlRigWithNewSettings(UMovieSceneControlRigParameterTrack* InTrack, const TMap<FName, FString>& InSettingsToOverride);
	
	/**
	* Delete anim layer at specified index in the level sequence open in Sequencer
	* @param Index The index where the anim layer exists; the Base layer (index 0) cannot be deleted
	* @return True if the layer was deleted
	*/
	UFUNCTION(BlueprintCallable, Category = "Editor Scripting | Sequencer Tools | Control Rig | Animation Layers", meta = (AICallable, AIAccessMode = "Write"))
	static UE_API bool DeleteAnimLayer(int32 Index);

	/**
	* Duplicate anim layer at specified index in the level sequence open in Sequencer
	* @param Index The index where the anim layer exists
	* @return The index of the new layer
	*/
	UFUNCTION(BlueprintCallable, Category = "Editor Scripting | Sequencer Tools | Control Rig | Animation Layers", meta = (AICallable, AIAccessMode = "Write"))
	static UE_API int32 DuplicateAnimLayer(int32 Index);

	/**
	* Extract the controls/objects currently selected in the editor out of the anim layer at the specified index into a
	* new layer. For a normal layer the selected items (and their keys) are removed from the source layer. For the Base
	* Layer (index 0) the items are duplicated into a new Override layer and only their keys are removed from the Base Layer.
	* @param Index The index of the anim layer to extract from
	* @return The index of the new layer
	*/
	UFUNCTION(BlueprintCallable, Category = "Editor Scripting | Sequencer Tools | Control Rig | Animation Layers", meta = (AICallable, AIAccessMode = "Write"))
	static UE_API int32 ExtractAnimLayer(int32 Index);

	/**
	* Add an anim layer containing the controls and objects selected in Sequencer, adding the Base layer first if the sequence has no layers
	* @return The index of the created anim layer
	*/
	UFUNCTION(BlueprintCallable, Category = "Editor Scripting | Sequencer Tools | Control Rig | Animation Layers", meta = (AICallable, AIAccessMode = "Write"))
	static UE_API int32 AddAnimLayerFromSelection();

	/**
	* Create anim layers from the rows of the tracks selected in Sequencer, same-named rows share a layer
	* @param bAddToExistingLayers If a layer with the same name exists, add to it if true, otherwise create a new layer with a number added to the name
	* @return True if anim layers were created
	*/
	UFUNCTION(BlueprintCallable, Category = "Editor Scripting | Sequencer Tools | Control Rig | Animation Layers", meta = (AICallable, AIAccessMode = "Write"))
	static UE_API bool CreateAnimLayersFromSelectedTracks(bool bAddToExistingLayers = false);

	/**
	* Move Anim Layer to new index, this will also change evaluation order
	* @param OldIndex The old index where the anim layer exists, can not be zero, can not move the base layer
	* @param NewIndex The new where the anim layer exists, can not be zero, can not move into the base layer.
	* @return True if the layer was moved
	*/
	UFUNCTION(BlueprintCallable, Category = "Editor Scripting | Sequencer Tools | Control Rig | Animation Layers", meta = (AICallable, AIAccessMode = "Write"))
	static UE_API bool ReorderAnimLayers(int32 OldIndex, int32 NewIndex);


	UE_DEPRECATED(5.6, "Use MergeAnimLayersWithSettings that takes FMergeAnimLayerSettings")
	UFUNCTION(BlueprintCallable, Category = "Editor Scripting | Sequencer Tools | Control Rig | AnimationLayers", meta = (DeprecatedFunction, DeprecationMessage = "Use MergeAnimLayersWithSettings that takes FMergeAnimLayerSettings"))
	static UE_API bool MergeAnimLayers(const TArray<int32>& Indices);

	/**
	* Merge specified anim layers into one layer. Will merge onto the anim layer with the lowest index
	* @param Indices The indices to merge
	* @param MergeAnimLayerSettings Settings with per frame or key options and key reduction
	* @return True if the layers were merged
	*/

	UFUNCTION(BlueprintCallable, Category = "Editor Scripting | Sequencer Tools | Control Rig | Animation Layers", meta = (AICallable, AIAccessMode = "Write"))
	static UE_API bool MergeAnimLayersWithSettings(const TArray<int32>& Indices, const FMergeAnimLayerSettings& MergeAnimLayerSettings);

	/**
	* Get the anim layers of the level sequence open in Sequencer. With the default bAddIfDoesNotExist this adds anim layer data (a Base layer)
	* to the sequence when it has none, so pass false for a read-only query.
	* @param bAddIfDoesNotExist If it doesn't exist create it
	* @return The anim layers; empty when the sequence has none and bAddIfDoesNotExist is false
	*/
	UFUNCTION(BlueprintCallable, Category = "Editor Scripting | Sequencer Tools | Control Rig | Animation Layers", meta = (AICallable, AIAccessMode = "Write"))
	static UE_API TArray<UAnimLayer*> GetAnimLayers(bool bAddIfDoesNotExist = true);
	
	/**
	* Get the index of an anim layer in the level sequence open in Sequencer
	* @param AnimLayer The anim layer to get the index for; it must belong to that sequence
	* @return The anim layer's index
	*/
	UFUNCTION(BlueprintCallable, Category = "Editor Scripting | Sequencer Tools | Control Rig | Animation Layers", meta = (AICallable, AIAccessMode = "Read"))
	static UE_API int32 GetAnimLayerIndex(UAnimLayer* AnimLayer);

	/**
	* Get the selection sets of the level sequence open in Sequencer. With the default bAddIfDoesNotExist this adds selection set data
	* to the sequence when it has none, so pass false for a read-only query.
	* @param bAddIfDoesNotExist If it doesn't exist create it
	* @return The selection sets object for the sequence, or null when it has none and bAddIfDoesNotExist is false
	*/
	UFUNCTION(BlueprintCallable, Category = "Editor Scripting | Sequencer Tools | Control Rig | Selection Sets", meta = (AICallable, AIAccessMode = "Write"))
	static UE_API UAIESelectionSets* GetSelectionSets(bool bAddIfDoesNotExist = true);

	/*
	* Async variants. Each validates its inputs immediately, then runs the matching synchronous function after the next
	* editor world tick, so edits made just before the call are evaluated first. Canceling before then skips the work.
	* Edits are captured in the call's undo step. Edit variants complete after one more world tick so the result reflects
	* the evaluated edit; read variants complete with their value. The result fails with the error the synchronous function
	* would raise, or when an input is destroyed before the work runs. Canceling or timing out after an edit has run still fails
	* the result, but the edit stays applied.
	*/

	/** BakeToControlRigFromReference as an async operation. See BakeToControlRigFromReference for the parameters. */
	UFUNCTION(meta = (PythonCallable, AICallable, AIAccessMode = "Write"))
	static UE_API UAsyncFunctionResultVoid* BakeToControlRigFromReferenceAsync(UWorld* World, ULevelSequence* LevelSequence, const FControlRigAssetStrongReference& InRef,
		UAnimSeqExportOption* ExportOptions, bool bReduceKeys, float Tolerance, const FMovieSceneBindingProxy& Binding, bool bResetControls = true);

	/** LoadAnimSequenceIntoControlRigSectionWithRange as an async operation. See LoadAnimSequenceIntoControlRigSectionWithRange for the parameters. */
	UFUNCTION(meta = (PythonCallable, AICallable, AIAccessMode = "Write"))
	static UE_API UAsyncFunctionResultVoid* LoadAnimSequenceIntoControlRigSectionWithRangeAsync(UMovieSceneSection* MovieSceneSection, UAnimSequence* AnimSequence,
		USkeletalMeshComponent* SkelMeshComp, FFrameNumber InStartFrame, bool bUseCustomAnimRange, FFrameNumber AnimStartRange, FFrameNumber AnimEndRange,
		EMovieSceneTimeUnit TimeUnit = EMovieSceneTimeUnit::DisplayRate, bool bKeyReduce = false, float Tolerance = 0.001f,
		EMovieSceneKeyInterpolation Interpolation = EMovieSceneKeyInterpolation::SmartAuto, bool bResetControls = true, bool bOntoSelectedControls = false);

	/** BakeControlRigSpace as an async operation. See BakeControlRigSpace for the parameters. */
	UFUNCTION(meta = (PythonCallable, AICallable, AIAccessMode = "Write"))
	static UE_API UAsyncFunctionResultVoid* BakeControlRigSpaceAsync(ULevelSequence* InSequence, UControlRig* InControlRig, const TArray<FName>& InControlNames,
		FRigSpacePickerBakeSettings InSettings, EMovieSceneTimeUnit TimeUnit = EMovieSceneTimeUnit::DisplayRate);

	/** BakeConstraintsWithSettings as an async operation. See BakeConstraintsWithSettings for the parameters. */
	UFUNCTION(meta = (PythonCallable, AICallable, AIAccessMode = "Write"))
	static UE_API UAsyncFunctionResultVoid* BakeConstraintsWithSettingsAsync(UWorld* World, const TArray<UTickableConstraint*>& Constraints, const FBakingAnimationKeySettings& Settings);

	/** CollapseControlRigAnimLayersWithSettings as an async operation. See CollapseControlRigAnimLayersWithSettings for the parameters. */
	UFUNCTION(meta = (PythonCallable, AICallable, AIAccessMode = "Write"))
	static UE_API UAsyncFunctionResultVoid* CollapseControlRigAnimLayersWithSettingsAsync(ULevelSequence* InSequence, UMovieSceneControlRigParameterTrack* InTrack,
		const FBakingAnimationKeySettings& InSettings);

	/** MergeAnimLayersWithSettings as an async operation. See MergeAnimLayersWithSettings for the parameters. */
	UFUNCTION(meta = (PythonCallable, AICallable, AIAccessMode = "Write"))
	static UE_API UAsyncFunctionResultVoid* MergeAnimLayersWithSettingsAsync(const TArray<int32>& Indices, const FMergeAnimLayerSettings& MergeAnimLayerSettings);

	/** SnapControlRig as an async operation. See SnapControlRig for the parameters. */
	UFUNCTION(meta = (PythonCallable, AICallable, AIAccessMode = "Write"))
	static UE_API UAsyncFunctionResultVoid* SnapControlRigAsync(ULevelSequence* LevelSequence, FFrameNumber StartFrame, FFrameNumber EndFrame,
		const FControlRigSnapperSelection& ChildrenToSnap, const FControlRigSnapperSelection& ParentToSnap, const UControlRigSnapSettings* SnapSettings,
		EMovieSceneTimeUnit TimeUnit = EMovieSceneTimeUnit::DisplayRate);

	/** ExportAnimSequenceFromSequencer as an async operation. See ExportAnimSequenceFromSequencer for the parameters. */
	UFUNCTION(meta = (PythonCallable, AICallable, AIAccessMode = "Write"))
	static UE_API UAsyncFunctionResultVoid* ExportAnimSequenceFromSequencerAsync(UAnimSequence* AnimSequence, UAnimSeqExportOption* ExportOption,
		const FMovieSceneBindingProxy& Binding, bool bCreateLink);

	/** ImportFBXToControlRigTrack as an async operation. See ImportFBXToControlRigTrack for the parameters. */
	UFUNCTION(meta = (PythonCallable, AICallable, AIAccessMode = "Write"))
	static UE_API UAsyncFunctionResultVoid* ImportFBXToControlRigTrackAsync(UWorld* World, ULevelSequence* InSequence, UMovieSceneControlRigParameterTrack* InTrack,
		UMovieSceneControlRigParameterSection* InSection, const TArray<FString>& SelectedControlRigNames,
		UMovieSceneUserImportFBXControlRigSettings* ImportFBXControlRigSettings, const FString& ImportFilename);

	/** ExportFBXFromControlRigSection as an async operation. See ExportFBXFromControlRigSection for the parameters. */
	UFUNCTION(meta = (PythonCallable, AICallable, AIAccessMode = "Write"))
	static UE_API UAsyncFunctionResultVoid* ExportFBXFromControlRigSectionAsync(ULevelSequence* Sequence, const UMovieSceneControlRigParameterSection* Section,
		const UMovieSceneUserExportFBXControlRigSettings* ExportFBXControlRigSettings);

	/** GetActorWorldTransforms read after the next editor world tick. See GetActorWorldTransforms for the parameters. */
	UFUNCTION(meta = (PythonCallable, AICallable, AIAccessMode = "Read"))
	static UE_API UControlRigSequencerTransformsAsyncResult* GetActorWorldTransformsAsync(ULevelSequence* LevelSequence, AActor* Actor, const TArray<FFrameNumber>& Frames,
		EMovieSceneTimeUnit TimeUnit = EMovieSceneTimeUnit::DisplayRate);

	/** GetSkeletalMeshComponentWorldTransforms read after the next editor world tick. See GetSkeletalMeshComponentWorldTransforms for the parameters. */
	UFUNCTION(meta = (PythonCallable, AICallable, AIAccessMode = "Read"))
	static UE_API UControlRigSequencerTransformsAsyncResult* GetSkeletalMeshComponentWorldTransformsAsync(ULevelSequence* LevelSequence, USkeletalMeshComponent* SkeletalMeshComponent,
		const TArray<FFrameNumber>& Frames, EMovieSceneTimeUnit TimeUnit = EMovieSceneTimeUnit::DisplayRate, FName ReferenceName = NAME_None);

	/** GetControlRigWorldTransforms read after the next editor world tick. See GetControlRigWorldTransforms for the parameters. */
	UFUNCTION(meta = (PythonCallable, AICallable, AIAccessMode = "Read"))
	static UE_API UControlRigSequencerTransformsAsyncResult* GetControlRigWorldTransformsAsync(ULevelSequence* LevelSequence, UControlRig* ControlRig, FName ControlName,
		const TArray<FFrameNumber>& Frames, EMovieSceneTimeUnit TimeUnit = EMovieSceneTimeUnit::DisplayRate);

	/** GetControlValues read after the next editor world tick. See GetControlValues for the parameters. */
	UFUNCTION(meta = (PythonCallable, AICallable, AIAccessMode = "Read"))
	static UE_API UControlRigSequencerControlValuesAsyncResult* GetControlValuesAsync(ULevelSequence* LevelSequence, UControlRig* ControlRig, const TArray<FName>& ControlNames,
		const TArray<FFrameNumber>& Frames, EMovieSceneTimeUnit TimeUnit = EMovieSceneTimeUnit::DisplayRate);

	/** BatchGetControlTransforms read after the next editor world tick. See BatchGetControlTransforms for the parameters. */
	UFUNCTION(meta = (PythonCallable, AICallable, AIAccessMode = "Read"))
	static UE_API UControlRigSequencerControlTransformsAsyncResult* BatchGetControlTransformsAsync(ULevelSequence* LevelSequence, UControlRig* ControlRig,
		const TArray<FName>& ControlNames, const TArray<FFrameNumber>& Frames, EControlRigTransformSpace Space, EMovieSceneTimeUnit TimeUnit = EMovieSceneTimeUnit::DisplayRate);
};

#undef UE_API
