// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Kismet/BlueprintFunctionLibrary.h"
#include "SequencerCurveEditorObject.generated.h"

#define UE_API SEQUENCERSCRIPTINGEDITOR_API


class ISequencer;
class ULevelSequence;
class FCurveEditor;
struct FMovieSceneChannel;
class UMovieSceneSection;
struct FCurveModelID;
struct FCurveEditorTreeItemID;
class UCurveEditorFilterBase;

USTRUCT(BlueprintType)
struct FSequencerChannelProxy
{
	GENERATED_BODY()

	FSequencerChannelProxy()
		: Section(nullptr)
	{}

	FSequencerChannelProxy(const FName& InChannelName, UMovieSceneSection* InSection)
		: ChannelName(InChannelName)
		, Section(InSection)
	{}

	UPROPERTY(BlueprintReadWrite, Category = Channel)
	FName ChannelName;

	UPROPERTY(BlueprintReadWrite, Category = Channel)
	TObjectPtr<UMovieSceneSection> Section;
};

/** How the Curve Editor lays out the curves it shows */
UENUM(meta = (PythonType))
enum class ESequencerCurveEditorViewMode : uint8
{
	/** Curves overlap on one proportionally scaled value axis */
	Absolute,
	/** Each curve has its own graph with its values normalized to [-1, 1] */
	Stacked,
	/** Curves overlap, each with its values normalized to [-1, 1] */
	Normalized,
};


/*
* Class to hold sequencer curve editor functions
*/
UCLASS(MinimalAPI)
class USequencerCurveEditorObject : public UObject
{
public:

	GENERATED_BODY()

public:
	/** Open curve editor*/
	UFUNCTION(BlueprintCallable, Category = "Sequencer Curve Editor")
	UE_API void OpenCurveEditor();

	UFUNCTION(BlueprintPure, Category = "Sequencer Curve Editor")
	/** Is curve editor open*/
	UE_API bool IsCurveEditorOpen() const;

	UFUNCTION(BlueprintCallable, Category = "Sequencer Curve Editor")
	/** Close curve editor*/
	UE_API void CloseCurveEditor();

	UFUNCTION(BlueprintCallable, Category = "Sequencer Curve Editor")
	UE_API void ApplyFilter(UCurveEditorFilterBase* Filter);

	/**
	 * Apply a filter the caller has already initialized against this Curve Editor. ApplyFilter initializes the filter
	 * itself, which can reset settings the caller set after initializing it.
	 */
	UE_API void ApplyInitializedFilter(UCurveEditorFilterBase* Filter);

public:

	/** Gets the channel with selected keys */
	UFUNCTION(BlueprintPure, Category = "Sequencer Curve Editor")
	UE_API TArray<FSequencerChannelProxy> GetChannelsWithSelectedKeys();

	/** Gets the selected keys with this channel */
	UFUNCTION(BlueprintPure, Category = "Sequencer Curve Editor")
	UE_API TArray<int32> GetSelectedKeys(const FSequencerChannelProxy& ChannelProxy);

	/** Show curve  */
	UFUNCTION(BlueprintCallable, Category = "Sequencer Curve Editor")
	UE_API void ShowCurve(const FSequencerChannelProxy& Channel, bool bShowCurve);

	/** Is the curve displayed*/
	UFUNCTION(BlueprintCallable, Category = "Sequencer Curve Editor")
	UE_API bool IsCurveShown(const FSequencerChannelProxy& Channel);

	/** Select keys */
	UFUNCTION(BlueprintCallable, Category = "Sequencer Curve Editor")
	UE_API void SelectKeys(const FSequencerChannelProxy& Channel, const TArray<int32>& Indices);

	/** Empties the current selection. */
	UFUNCTION(BlueprintCallable, Category = "Sequencer Curve Editor")
	UE_API void EmptySelection();

	/** Set how the Curve Editor lays out its curves. The panel holds the mode whether or not the Curve Editor is open
	 * and applies it when it next updates. Raises when the Sequencer is gone. */
	UFUNCTION(meta = (PythonCallable))
	UE_API void SetViewMode(const ESequencerCurveEditorViewMode ViewMode);

	/** Get how the Curve Editor lays out its curves. Raises when the Sequencer is gone or the panel holds a custom view mode. */
	UFUNCTION(meta = (PythonCallable))
	UE_API ESequencerCurveEditorViewMode GetViewMode() const;

	/** Frame the open Curve Editor on the Sequencer time bounds and the values of every curve shown. Raises when the Sequencer is gone or the Curve Editor is closed. */
	UFUNCTION(meta = (PythonCallable))
	UE_API void FrameAll();

	/** Frame the keys selected in the open Curve Editor. Raises when the Sequencer is gone, the Curve Editor is closed
	 * or no keys are selected. */
	UFUNCTION(meta = (PythonCallable))
	UE_API void FrameSelection();

	/** Pin or unpin a channel's curve in the open Curve Editor tree, as the tree's pin button does on the channel's row. The row
	 * holds the channel for every section on that track row, so all of them are pinned or unpinned. A pinned curve stays shown when
	 * its row is not selected; unpinning also deselects the row. Raises when the Sequencer is gone, the Curve Editor is closed, or
	 * the channel has no Curve Editor tree row or no curve to pin. */
	UFUNCTION(meta = (PythonCallable))
	UE_API void PinCurve(const FSequencerChannelProxy& Channel, bool bPin);

	/** Whether a channel's curve is pinned in the Curve Editor. Raises when the Sequencer is gone. */
	UFUNCTION(meta = (PythonCallable))
	UE_API bool IsCurvePinned(const FSequencerChannelProxy& Channel);

	/** The Sequencer channels whose curves are pinned in the Curve Editor. Raises when the Sequencer is gone. */
	UFUNCTION(meta = (PythonCallable))
	UE_API TArray<FSequencerChannelProxy> GetPinnedChannels() const;

	/** Expand every item in the open Curve Editor tree. Raises when the Sequencer is gone or the Curve Editor is closed. */
	UFUNCTION(meta = (PythonCallable))
	UE_API void ExpandAllNodes();

	/** Collapse every item in the open Curve Editor tree. Raises when the Sequencer is gone or the Curve Editor is closed. */
	UFUNCTION(meta = (PythonCallable))
	UE_API void CollapseAllNodes();

	/** Sort the items of the open Curve Editor tree, as its Sort command does. Raises when the Sequencer is gone or the Curve Editor is closed. */
	UFUNCTION(meta = (PythonCallable))
	UE_API void SortAllNodes();

public:

	/** Get if a custom color for specified channel idendified by it's class and identifier exists */
	UFUNCTION(BlueprintCallable, Category = "Sequencer Curve Editor")
	UE_API bool HasCustomColorForChannel(UClass* Class, const FString& Identifier);

	/** Get custom color for specified channel idendified by it's class and identifier,if none exists will return white*/
	UFUNCTION(BlueprintCallable, Category = "Sequencer Curve Editor")
	UE_API FLinearColor GetCustomColorForChannel(UClass* Class, const FString& Identifier);

	/** Set Custom Color for specified channel idendified by it's class and identifier. This will be stored in editor user preferences.*/
	UFUNCTION(BlueprintCallable, Category = "Sequencer Curve Editor")
	UE_API void SetCustomColorForChannel(UClass* Class, const FString& Identifier, const FLinearColor& NewColor);

	/** Set Custom Color for specified channels idendified by it's class and identifiers. This will be stored in editor user preferences.*/
	UFUNCTION(BlueprintCallable, Category = "Sequencer Curve Editor")
	UE_API void SetCustomColorForChannels(UClass* Class, const TArray<FString>& Identifiers, const TArray<FLinearColor>& NewColors);

	/** Set Random Colors for specified channels idendified by it's class and identifiers. This will be stored in editor user preferences.*/
	UFUNCTION(BlueprintCallable, Category = "Sequencer Curve Editor")
	UE_API void SetRandomColorForChannels(UClass* Class, const TArray<FString>& Identifiers);

	/** Delete for specified channel idendified by it's class and identifier.*/
	UFUNCTION(BlueprintCallable, Category = "Sequencer Curve Editor")
	UE_API void DeleteColorForChannels(UClass* Class, const FString& Identifier);

public:

	/** Binds this object to the Sequencer its functions act on */
	UE_API void SetSequencer(TSharedPtr<ISequencer>& InSequencer);

public:

	/**
	 * Utility function to get curve, if it exists,  from a section and a name
	 */
	UE_API TOptional<FCurveModelID> GetCurve(UMovieSceneSection* InSection, const FName& InName);

	/**
	Utility function to get curve editor
	*/
	UE_API TSharedPtr<FCurveEditor> GetCurveEditor() const;

private:
	/**
	 * The curve editor behind CurrentSequencer, which always has a panel. Raises and returns null when the Sequencer
	 * is gone, when it has no curve editor, or when bInRequireOpen is set and the curve editor is closed.
	 */
	TSharedPtr<FCurveEditor> GetCurveEditorOrRaise(const TCHAR* InOperation, bool bInRequireOpen) const;

	/** The Curve Editor tree item of a Sequencer channel, or an invalid ID when the channel has none. */
	FCurveEditorTreeItemID FindCurveEditorTreeItem(const FSequencerChannelProxy& InChannel) const;

	//internal sequencer
	TWeakPtr<ISequencer> CurrentSequencer;
};

#undef UE_API
