// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"
#include "ToolsetRegistry/ToolsetDefinition.h"
#include "MovieSceneBindingProxy.h"
#include "WidgetAnimationToolset.generated.h"

class UWidgetBlueprint;
class UWidgetAnimation;
class UMovieScene2DTransformSection;
class UMovieSceneWidgetMaterialTrack;

/**
 * Widget animation summary. Returned by ListWidgetAnimations / FindWidgetAnimation /
 * CreateWidgetAnimation.
 */
USTRUCT(BlueprintType)
struct FWidgetAnimationInfo
{
	GENERATED_BODY()

	/** The animation asset. Pass to AddWidgetToAnimation and every SequencerScripting tool that accepts a UMovieSceneSequence. */
	UPROPERTY(BlueprintReadOnly, Category = "WidgetAnimationToolset")
	TObjectPtr<UWidgetAnimation> Animation = nullptr;

	/** Internal asset name (also the Blueprint variable name for runtime access). */
	UPROPERTY(BlueprintReadOnly, Category = "WidgetAnimationToolset")
	FName AnimationName;

	/** User-facing display label shown in the Animations panel. Defaults to AnimationName
	  * after CreateWidgetAnimation; SetWidgetAnimationDisplayLabel overrides it. */
	UPROPERTY(BlueprintReadOnly, Category = "WidgetAnimationToolset")
	FString DisplayLabel;

	/** Playback length in seconds. */
	UPROPERTY(BlueprintReadOnly, Category = "WidgetAnimationToolset")
	float LengthSeconds = 0.0f;

	/** Number of bindings (possessables) registered on this animation. */
	UPROPERTY(BlueprintReadOnly, Category = "WidgetAnimationToolset")
	int32 BindingCount = 0;
};

/**
 * One binding on a widget animation and the widget it animates. Returned by GetWidgetAnimationBindingInfos.
 */
USTRUCT(BlueprintType)
struct FWidgetAnimationBindingInfo
{
	GENERATED_BODY()

	/** The binding. Pass its BindingID to RemoveWidgetBinding, or the proxy to any SequencerScripting tool. */
	UPROPERTY(BlueprintReadOnly, Category = "WidgetAnimationToolset")
	FMovieSceneBindingProxy Binding;

	/** Name of the widget this binding animates. When the binding animates several widgets, the first one. */
	UPROPERTY(BlueprintReadOnly, Category = "WidgetAnimationToolset")
	FName WidgetName;

	/** For a binding to a widget's slot, the name of the widget that owns the slot. None otherwise. */
	UPROPERTY(BlueprintReadOnly, Category = "WidgetAnimationToolset")
	FName SlotWidgetName;

	/** True when the binding animates the Widget Blueprint's root (the user widget itself). */
	UPROPERTY(BlueprintReadOnly, Category = "WidgetAnimationToolset")
	bool bIsRootWidget = false;

	/**
	 * False when none of the widgets this binding animates is in the Widget Blueprint's widget tree, or when the
	 * binding has no widget entry at all (an orphaned binding that is safe to remove).
	 */
	UPROPERTY(BlueprintReadOnly, Category = "WidgetAnimationToolset")
	bool bWidgetExists = false;
};

/**
 * The active channels of a 2D transform section. A channel that is false keeps its keys but does not drive the widget.
 */
USTRUCT(BlueprintType)
struct FWidgetAnimation2DTransformChannels
{
	GENERATED_BODY()

	UPROPERTY(BlueprintReadWrite, EditAnywhere, Category = "WidgetAnimationToolset")
	bool bTranslationX = false;

	UPROPERTY(BlueprintReadWrite, EditAnywhere, Category = "WidgetAnimationToolset")
	bool bTranslationY = false;

	UPROPERTY(BlueprintReadWrite, EditAnywhere, Category = "WidgetAnimationToolset")
	bool bRotation = false;

	UPROPERTY(BlueprintReadWrite, EditAnywhere, Category = "WidgetAnimationToolset")
	bool bScaleX = false;

	UPROPERTY(BlueprintReadWrite, EditAnywhere, Category = "WidgetAnimationToolset")
	bool bScaleY = false;

	UPROPERTY(BlueprintReadWrite, EditAnywhere, Category = "WidgetAnimationToolset")
	bool bShearX = false;

	UPROPERTY(BlueprintReadWrite, EditAnywhere, Category = "WidgetAnimationToolset")
	bool bShearY = false;
};

/**
 * UMG Widget Animation toolset for AI-driven authoring of UWidgetAnimation assets.
 *
 * UWidgetAnimation extends UMovieSceneSequence, so every UMovieSceneSequenceExtensions,
 * UMovieSceneTrackExtensions, UMovieSceneSectionExtensions, and UMovieSceneConditionExtensions
 * method that accepts a UMovieSceneSequence, UMovieSceneTrack, UMovieSceneSection, or
 * channel works on widget animations unmodified. Use this toolset for the UMG-specific
 * lifecycle and binding work; use those SequencerScripting providers for tracks,
 * sections, keyframes, and conditions.
 */
UCLASS(BlueprintType)
class UWidgetAnimationToolset : public UToolsetDefinition
{
	GENERATED_BODY()

public:
	// ---- Lifecycle ----

	/**
	 * Create a new UWidgetAnimation on a Widget Blueprint and return its summary.
	 * The empty FWidgetAnimationInfo return signals failure (Animation == nullptr).
	 * @param AnimationName Internal asset name. Must not collide with an existing animation.
	 * @param LengthSeconds Initial playback-range length in seconds. Must be finite and > 0. Defaults to 1.0s.
	 */
	UFUNCTION(BlueprintCallable, meta = (AICallable, AIAccessMode = "Write"), Category = "WidgetAnimation|Lifecycle")
	static FWidgetAnimationInfo CreateWidgetAnimation(
		UWidgetBlueprint* WidgetBlueprint,
		FName AnimationName,
		float LengthSeconds = 1.0f);

	/** List all animations on a Widget Blueprint. */
	UFUNCTION(BlueprintCallable, meta = (AICallable, AIAccessMode = "Read"), Category = "WidgetAnimation|Lifecycle")
	static TArray<FWidgetAnimationInfo> ListWidgetAnimations(UWidgetBlueprint* WidgetBlueprint);

	/** Find an animation by internal name. Returns empty info (Animation == nullptr) when not found. */
	UFUNCTION(BlueprintCallable, meta = (AICallable, AIAccessMode = "Read"), Category = "WidgetAnimation|Lifecycle")
	static FWidgetAnimationInfo FindWidgetAnimation(
		UWidgetBlueprint* WidgetBlueprint,
		FName AnimationName);

	/** Rename an animation. NewName must not collide with an existing animation on the blueprint. */
	UFUNCTION(BlueprintCallable, meta = (AICallable, AIAccessMode = "Write"), Category = "WidgetAnimation|Lifecycle")
	static bool RenameWidgetAnimation(
		UWidgetBlueprint* WidgetBlueprint,
		UWidgetAnimation* Animation,
		FName NewName);

	/** Set the user-facing display label shown in the Animations panel. */
	UFUNCTION(BlueprintCallable, meta = (AICallable, AIAccessMode = "Write"), Category = "WidgetAnimation|Lifecycle")
	static bool SetWidgetAnimationDisplayLabel(
		UWidgetAnimation* Animation,
		const FString& DisplayLabel);

	/**
	 * Set the animation playback length in seconds. Updates the MovieScene playback
	 * range to [0, LengthSeconds] in tick resolution. LengthSeconds must be finite and > 0.
	 */
	UFUNCTION(BlueprintCallable, meta = (AICallable, AIAccessMode = "Write"), Category = "WidgetAnimation|Lifecycle")
	static bool SetWidgetAnimationLength(
		UWidgetAnimation* Animation,
		float LengthSeconds);

	/** Remove an animation from a Widget Blueprint. */
	UFUNCTION(BlueprintCallable, meta = (AICallable, AIAccessMode = "Write"), Category = "WidgetAnimation|Lifecycle")
	static bool RemoveWidgetAnimation(
		UWidgetBlueprint* WidgetBlueprint,
		UWidgetAnimation* Animation);

	// ---- Bindings ----

	/**
	 * Add a UWidget (or a UPanelSlot with non-null content) as a possessable binding on a
	 * widget animation. Returns a FMovieSceneBindingProxy usable with every SequencerScripting
	 * method that takes a binding (MovieSceneBindingExtensions.AddTrack, etc.).
	 *
	 * ObjectToBind must be either:
	 *   - A UWidget inside the Widget Blueprint's tree (typical case: animate a child widget's properties).
	 *   - A UPanelSlot whose Content is non-null (animate slot properties like padding/anchors).
	 *
	 * The Widget Blueprint must have a compiled GeneratedClass. The implementation compiles the
	 * blueprint if needed before binding.
	 */
	UFUNCTION(BlueprintCallable, meta = (AICallable, AIAccessMode = "Write"), Category = "WidgetAnimation|Bindings")
	static FMovieSceneBindingProxy AddWidgetToAnimation(
		UWidgetBlueprint* WidgetBlueprint,
		UWidgetAnimation* Animation,
		UObject* ObjectToBind);

	/** Get all bindings on a widget animation as FMovieSceneBindingProxy entries. */
	UFUNCTION(BlueprintCallable, meta = (AICallable, AIAccessMode = "Read"), Category = "WidgetAnimation|Bindings")
	static TArray<FMovieSceneBindingProxy> GetWidgetAnimationBindings(UWidgetAnimation* Animation);

	/** Remove a binding (by GUID) from a widget animation. Removes both the MovieScene possessable and the UMG binding entry. */
	UFUNCTION(BlueprintCallable, meta = (AICallable, AIAccessMode = "Write"), Category = "WidgetAnimation|Bindings")
	static bool RemoveWidgetBinding(UWidgetAnimation* Animation, FGuid BindingGuid);

	/**
	 * Lists the bindings on a widget animation with the widget each one animates and whether it still exists, so a
	 * binding left behind by a deleted or renamed widget can be found and passed to RemoveWidgetBinding.
	 * @param WidgetBlueprint The Widget Blueprint that owns the animation.
	 * @param Animation The animation to inspect.
	 */
	UFUNCTION(BlueprintCallable, meta = (AICallable, AIAccessMode = "Read"), Category = "WidgetAnimation|Bindings")
	static TArray<FWidgetAnimationBindingInfo> GetWidgetAnimationBindingInfos(UWidgetBlueprint* WidgetBlueprint, UWidgetAnimation* Animation);

	/**
	 * Reads which channels of a 2D transform section are active (translation X/Y, rotation, scale X/Y, shear X/Y).
	 * Inactive channels keep their keys but do not drive the widget.
	 */
	UFUNCTION(BlueprintCallable, meta = (AICallable, AIAccessMode = "Read"), Category = "WidgetAnimation|Tracks")
	static FWidgetAnimation2DTransformChannels GetTransformMask2D(UMovieScene2DTransformSection* Section);

	/**
	 * Sets which channels of a 2D transform section are active. This is the scripted form of the Active Channels
	 * menu in the animation editor. Inactive channels keep their keys. Returns false for a null section.
	 */
	UFUNCTION(BlueprintCallable, meta = (AICallable, AIAccessMode = "Write"), Category = "WidgetAnimation|Tracks")
	static bool SetTransformMask2D(UMovieScene2DTransformSection* Section, const FWidgetAnimation2DTransformChannels& Channels);

	/**
	 * Sets the brush property that a Widget Material track animates, as the chain of property names from the
	 * bound widget to the brush that holds the material (for example ["Brush"] on an Image, or
	 * ["BackgroundImage"] on a Border). A track with no brush property path animates nothing.
	 * Also sets the track's name from the path. Returns false for a null track or an empty path.
	 */
	UFUNCTION(BlueprintCallable, meta = (AICallable, AIAccessMode = "Write"), Category = "WidgetAnimation|Tracks")
	static bool SetWidgetMaterialTrackBrushPropertyPath(UMovieSceneWidgetMaterialTrack* Track, const TArray<FName>& BrushPropertyPath);

	/** Gets the brush property path of a Widget Material track. Empty for a null track or a track that has none set. */
	UFUNCTION(BlueprintCallable, meta = (AICallable, AIAccessMode = "Read"), Category = "WidgetAnimation|Tracks")
	static TArray<FName> GetWidgetMaterialTrackBrushPropertyPath(UMovieSceneWidgetMaterialTrack* Track);
};
