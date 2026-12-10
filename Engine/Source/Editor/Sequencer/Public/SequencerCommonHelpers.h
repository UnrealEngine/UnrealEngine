// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "CoreMinimal.h"
#include "Widgets/Input/SNumericDropDown.h"
#include "Containers/ArrayView.h"
#include "Misc/FrameNumber.h"
#include "MVVM/ViewModels/ViewModel.h"
#include "MVVM/ViewModels/ViewModelHierarchy.h"

#define UE_API SEQUENCER_API

#define LOCTEXT_NAMESPACE "SequencerHelpers"

class FPropertyPath;
class FSequencer;
class IKeyArea;
class IPropertyHandle;
class ISequencer;
class UMovieSceneDecorationContainerObject;
class UMovieSceneSection;
class UMovieSceneTrack;
struct FKeyHandle;

namespace UE
{
namespace Sequencer
{
	class FChannelModel;
	class FObjectBindingModel;
	class IOutlinerExtension;
	struct FKeySelection;
	struct FViewModelVariantIterator;

} // namespace Sequencer
} // namespace UE


class SequencerHelpers
{
public:
	using FViewModel = UE::Sequencer::FViewModel;

	/**
	 * Gets the key areas from the requested node
	 */
	static UE_API void GetAllKeyAreas(TSharedPtr<FViewModel> DataModel, TSet<TSharedPtr<IKeyArea>>& KeyAreas);

	/**
	 * Gets the channels from the requested node
	 */
	static UE_API void GetAllChannels(TSharedPtr<FViewModel> DataModel, TSet<TSharedPtr<UE::Sequencer::FChannelModel>>& Channels);

	/**
	 * Get the section index that relates to the specified time
	 * @return the index corresponding to the highest overlapping section, or nearest section where no section overlaps the current time
	 */
	static UE_API int32 GetSectionFromTime(TArrayView<UMovieSceneSection* const> InSections, FFrameNumber Time);

	/**
	 * Get descendant nodes
	 */
	static UE_API void GetDescendantNodes(TSharedRef<FViewModel> DataModel, TSet<TSharedRef<FViewModel> >& Nodes);

	/**
	 * Gets all sections from the requested node
	 */
	static UE_API void GetAllSections(TSharedPtr<FViewModel> DataModel, TSet<TWeakObjectPtr<UMovieSceneSection>>& Sections);

	/**
	 * Perform default selection for the specified mouse event, based on the current hotspot
	 */
	static UE_API void PerformDefaultSelection(FSequencer& Sequencer, const FPointerEvent& MouseEvent);
	
	/*
	 * Remove duplicate keys
	 */
	static UE_API void RemoveDuplicateKeys(const UE::Sequencer::FKeySelection& KeySelection, TArrayView<FKeyHandle> KeyHandles);

	/*
	 * Remove duplicate keys, resolving the channel model that owns each key handle through the supplied
	 * function rather than the Sequencer key selection. This lets callers that maintain their own key
	 * selection (e.g. the Simple View tools) share the same duplicate-key removal logic.
	 */
	static UE_API void RemoveDuplicateKeys(TArrayView<FKeyHandle> KeyHandles
		, TFunctionRef<UE::Sequencer::TViewModelPtr<UE::Sequencer::FChannelModel>(FKeyHandle)> InGetChannelModelForKey);

	/**
	 * Attempt to summon a context menu for the current hotspot
	 */
	static UE_API TSharedPtr<SWidget> SummonContextMenu(FSequencer& Sequencer, const FGeometry& MyGeometry, const FPointerEvent& MouseEvent);

	/*
	 * Build a sub menu for adding a new track section
	 */
	static UE_API void BuildNewSectionMenu(const TWeakPtr<FSequencer>& InWeakSequencer
		, const int32 InRowIndex
		, const TWeakObjectPtr<UMovieSceneTrack>& InTrackWeak
		, FMenuBuilder& MenuBuilder);

	/*
	 * Build an inline menu or sub menu for editing track section(s)
	 */
	static UE_API void BuildEditSectionMenu(const TWeakPtr<FSequencer>& InWeakSequencer
		, const TArray<TWeakObjectPtr<>>& InWeakSections
		, FMenuBuilder& MenuBuilder
		, const bool bInSubMenu);

	/*
	* Build an inline menu or sub menu for editing track(s)
	*/
	static UE_API void BuildEditTrackMenu(const TWeakPtr<FSequencer>& InWeakSequencer
		, const TArray<TWeakObjectPtr<>>& InWeakTracks
		, FMenuBuilder& MenuBuilder
		, const bool bInSubMenu);

	/*
	 * Build an inline menu for editing decoration(s)
	 */
	static UE_API void BuildEditDecorationMenu(const TWeakPtr<FSequencer>& InWeakSequencer
		, const TArray<TWeakObjectPtr<>>& InWeakDecorations
		, FMenuBuilder& MenuBuilder);

	/*
	 * Build a menu for selection the blend algorithm
	 */
	static UE_API void BuildBlendingMenu(const TWeakPtr<FSequencer>& InWeakSequencer
		, const TWeakObjectPtr<UMovieSceneTrack>& InTrackWeak
		, FMenuBuilder& MenuBuilder);

	/*
	 * Build a menu for selected object bindings
	 */
	static UE_API void BuildObjectBindingMenu(const TWeakPtr<FSequencer>& InWeakSequencer
		, const UE::Sequencer::TViewModelPtr<UE::Sequencer::FObjectBindingModel>& InObjectBindingModel
		, FMenuBuilder& MenuBuilder);

	/**
	 * Gets all section objects from track area models
	 */
	static UE_API TArray<TWeakObjectPtr<>> GetSectionObjectsFromTrackAreaModels(const UE::Sequencer::FViewModelVariantIterator& InTrackAreaModels);

	/**
	 * Sorts an array of outliner items by start time of the first layer bar or selection order
	 * @param InSequencer The Sequencer that the outliner items belong to
	 * @param InItems The list of outliner items to sort
	 * @param bInSortByItemOrder If true, sorts by the order of the item in the array instead of by start time of the layer bar
	 * @param bInDescending If true, sorts in reverse order instead of ascending
	 * @param bInTransact If true, creates an editor transaction that can be undone
	 */
	static UE_API void SortOutlinerItems(ISequencer& InSequencer
		, const TArray<UE::Sequencer::TViewModelPtr<UE::Sequencer::IOutlinerExtension>>& InItems
		, const bool bInSortByItemOrder
		, const bool bInDescending
		, const bool bInTransact = true);

	/**
	 * Check if a decoration container has any compatible decorations that can be added.
	 * Returns true if there are compatible decorations that are not already present.
	 */
	static UE_API bool HasCompatibleDecorations(const UMovieSceneDecorationContainerObject* DecorationContainer);

	// Returns true if the container has any decorations that should be visible in the outliner
	// (implements IMovieSceneChannelDecoration or IMovieSceneSectionProviderDecoration).
	static UE_API bool HasOutlinerVisibleDecorations(const UMovieSceneDecorationContainerObject* Container);

	/**
	 * Populates a menu with "Add Decoration" entries for compatible decorations.
	 * When RestrictToDecorationClass is set, only entries for that decoration class are added, which lets a
	 * modifier row's add button offer adding additional sections of that same modifier rather than other modifiers.
	 */
	static UE_API void BuildDecorationMenu(FMenuBuilder& MenuBuilder
		, UMovieSceneDecorationContainerObject* DecorationContainer
		, const FGuid& ObjectBindingID
		, TWeakPtr<ISequencer> InSequencer
		, const FText& SectionLabel = FText()
		, const UClass* RestrictToDecorationClass = nullptr);

	/*
	 * Build an FPropertyPath from an IPropertyHandle. 
	 */
	static UE_API FPropertyPath PropertyHandleToPropertyPath(const IPropertyHandle& InPropertyHandle);
};

#undef LOCTEXT_NAMESPACE

#undef UE_API
