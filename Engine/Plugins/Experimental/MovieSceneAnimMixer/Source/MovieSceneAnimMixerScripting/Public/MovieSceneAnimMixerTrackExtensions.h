// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Kismet/BlueprintFunctionLibrary.h"
#include "ToolsetCore/ToolsetProvider.h"

#include "MovieSceneAnimMixerTrackExtensions.generated.h"

class UAnimSequenceBase;
class UControlRig;
class UMovieSceneAnimationMixerLayer;
class UMovieSceneAnimationMixerTrack;
class UMovieSceneAnimTransitionSectionBase;
class UMovieSceneSection;
class UMovieSceneTrack;
struct FFrameNumber;
struct FGuid;

#define UE_API MOVIESCENEANIMMIXERSCRIPTING_API

/**
 * Function library containing methods that extend UMovieSceneAnimationMixerTrack for scripting.
 */
UCLASS()
class UMovieSceneAnimMixerTrackExtensions : public UBlueprintFunctionLibrary, public IToolsetProvider
{
	GENERATED_BODY()

public:

	// Get all layers in this mixer track
	UFUNCTION(BlueprintPure, Category = "Sequencer|AnimMixer", meta=(ScriptMethod, AICallable, AIAccessMode="Read"))
	static UE_API TArray<UMovieSceneAnimationMixerLayer*> GetLayers(UMovieSceneAnimationMixerTrack* Track);

	// Get the number of layers in this mixer track
	UFUNCTION(BlueprintPure, Category = "Sequencer|AnimMixer", meta=(ScriptMethod, AICallable, AIAccessMode="Read"))
	static UE_API int32 GetLayerCount(UMovieSceneAnimationMixerTrack* Track);

	// Add a new empty layer at the end
	UFUNCTION(BlueprintCallable, Category = "Sequencer|AnimMixer", meta=(ScriptMethod, AICallable, AIAccessMode="Write"))
	static UE_API UMovieSceneAnimationMixerLayer* AddLayer(UMovieSceneAnimationMixerTrack* Track);

	// Insert an empty layer, shifting existing layers down. An index above the layer count appends;
	// a negative index is rejected without changing the track.
	UFUNCTION(BlueprintCallable, Category = "Sequencer|AnimMixer", meta=(ScriptMethod, AICallable, AIAccessMode="Write"))
	static UE_API UMovieSceneAnimationMixerLayer* InsertLayer(UMovieSceneAnimationMixerTrack* Track, int32 Index);

	/**
	 * Remove a layer and everything on it: its animation sections, the transitions between them and any child track.
	 * Layers above it move down one index. An index outside the existing layers is rejected without changes.
	 */
	UFUNCTION(meta=(PythonCallable, AICallable, AIAccessMode="Write"))
	static UE_API void RemoveLayer(UMovieSceneAnimationMixerTrack* Track, int32 LayerIndex);

	// Add a skeletal animation at a tick-resolution frame. LayerIndex -1 places it on the next free row;
	// otherwise it identifies an existing layer, or equals the layer count to append one. Existing layers may
	// contain animation sections, but not a child track. Raises an error when no object binding owns the track.
	UFUNCTION(BlueprintCallable, Category = "Sequencer|AnimMixer", meta=(ScriptMethod, AICallable, AIAccessMode="Write"))
	static UE_API UMovieSceneSection* AddAnimation(UMovieSceneAnimationMixerTrack* Track, int32 LayerIndex, FFrameNumber StartFrame, UAnimSequenceBase* AnimSequence);

	/**
	 * Add a skeletal animation starting at a display-rate frame. LayerIndex identifies an existing layer, or
	 * equals the layer count to append one. The section is created at its final position, so transitions
	 * are computed only against the sections it overlaps there.
	 */
	UFUNCTION(meta=(PythonCallable, AICallable, AIAccessMode="Write"))
	static UE_API UMovieSceneSection* AddAnimationAtDisplayFrame(
		UMovieSceneAnimationMixerTrack* Track,
		int32 LayerIndex,
		int32 StartFrame,
		UAnimSequenceBase* AnimSequence);

	// Get all transition sections that reference the given section as either "from" or "to"
	UFUNCTION(BlueprintPure, Category = "Sequencer|AnimMixer", meta=(ScriptMethod, AICallable, AIAccessMode="Read"))
	static UE_API TArray<UMovieSceneAnimTransitionSectionBase*> GetTransitionsForSection(UMovieSceneAnimationMixerTrack* Track, UMovieSceneSection* Section);

	// Get the transition between two specific sections, or nullptr if none exists
	UFUNCTION(BlueprintPure, Category = "Sequencer|AnimMixer", meta=(ScriptMethod, AICallable, AIAccessMode="Read"))
	static UE_API UMovieSceneAnimTransitionSectionBase* GetTransitionBetween(UMovieSceneAnimationMixerTrack* Track, UMovieSceneSection* FromSection, UMovieSceneSection* ToSection);

	// Add a child track (e.g. Control Rig) to a specific layer.
	// This is the UI operation of adding a track type to an empty mixer layer.
	// The track will occupy the entire layer (layers support either sections or a child track, not both).
	// LayerIndex may equal the current count to append one layer; negative and sparse indices are rejected.
	UFUNCTION(BlueprintCallable, Category = "Sequencer|AnimMixer", meta=(ScriptMethod, AICallable, AIAccessMode="Write"))
	static UE_API UMovieSceneTrack* AddChildTrackToLayer(UMovieSceneAnimationMixerTrack* Track, FGuid ObjectBinding, TSubclassOf<UMovieSceneTrack> TrackClass, int32 LayerIndex);

};

#undef UE_API
