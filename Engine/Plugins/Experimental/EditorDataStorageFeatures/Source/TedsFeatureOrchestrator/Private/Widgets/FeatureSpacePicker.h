// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "CoreMinimal.h"
#include "Elements/Interfaces/TypedElementDataStorageUiInterface.h"
#include "Framework/Commands/UIAction.h"
#include "Framework/MultiBox/MultiBoxDefs.h"
#include "SlateSignal.h"
#include "Layout/Children.h"
#include "TedsFeatureOrchestratorSpaceModel.h"
#include "Widgets/SCompoundWidget.h"
#include "Widgets/SPanel.h"
#include "FeatureSpacePicker.generated.h"

class FMenuBuilder;
class SComboButton;
class STextBlock;
class UToolMenu;

namespace UE::Editor::DataStorage::FeatureOrchestrator
{
	class FFeatureSpaceModel;
	struct FFeatureSpaceSummary;
}

/** Builds a space picker for the space model shown by the FFeatureOrchestratorHostScope found from the target row, or the current scope. */
USTRUCT()
struct FFeatureSpacePickerConstructor : public FTypedElementWidgetConstructor
{
	GENERATED_BODY()

	FFeatureSpacePickerConstructor();
	virtual ~FFeatureSpacePickerConstructor() override = default;

protected:
	virtual TSharedPtr<SWidget> CreateWidget(
		UE::Editor::DataStorage::ICoreProvider* DataStorage,
		UE::Editor::DataStorage::IUiProvider* DataStorageUi,
		UE::Editor::DataStorage::RowHandle TargetRow,
		UE::Editor::DataStorage::RowHandle WidgetRow,
		const UE::Editor::DataStorage::FMetaDataView& Arguments
	) override;
};

namespace UE::Editor::DataStorage::FeatureOrchestrator
{

/** The spaces menu, SpaceMenuName. @see TedsFeatureOrchestratorSpaceMenu.h */
namespace SpaceMenu
{
	/** The label of a space with changes that aren't saved. */
	FText MakeModifiedLabel(const FText& Name);

	/** The tooltip of a space: where it is kept, what it is based on, and whether it is modified or unavailable. */
	FText MakeSpaceToolTip(const FFeatureSpaceSummary& Space);

	/** Adds the available spaces to the menu. */
	void FillSpaces(UToolMenu* Menu, const TSharedRef<FFeatureSpaceModel>& Model);

	/** Adds what can be done to one space. */
	void FillSpaceActions(UToolMenu* Menu, const TSharedRef<FFeatureSpaceModel>& Model, const FFeatureSpaceRef& Space);

	/** Adds a segment's menu's sections for its space: "SegmentPin" (Pin or Unpin), then those of FillSpaceActions. */
	void FillSegment(UToolMenu* Menu, const TSharedRef<FFeatureSpaceModel>& Model, const FFeatureSpaceRef& Space);

	/** Generates the spaces menu for a model, registering it first if it isn't yet. */
	TSharedRef<SWidget> MakeWidget(const TSharedRef<FFeatureSpaceModel>& Model);

	/** Generates a segment's menu, SpaceSegmentMenuName, for a space of a model, registering it first if it isn't yet. */
	TSharedRef<SWidget> MakeSegmentWidget(const TSharedRef<FFeatureSpaceModel>& Model, const FFeatureSpaceRef& Space);

	/** Asks for a name and a location, then saves the space there as a new space based on it. */
	void OpenSaveAsDialog(const TSharedRef<FFeatureSpaceModel>& Model, const FFeatureSpaceRef& Space);

	/** Asks for a new name for the space, then renames it. */
	void OpenRenameDialog(const TSharedRef<FFeatureSpaceModel>& Model, const FFeatureSpaceRef& Space);
}

/**
 * Lays out a space picker's segments, then its dropdown, in a row, fitting them to the width it is given:
 * 1. every segment with its icon and its name, if they all fit;
 * 2. otherwise every segment with its icon only, all of them together, so picking another segment moves nothing;
 * 3. otherwise icons only, leaving segments out from the right, but never the active one, until the rest fit. Those left
 *    out are in the dropdown, which lists every space.
 * The widths are measured from the segments' names and icons, not from what is on screen, so the arrangement depends on
 * the width alone and never flickers between two. It asks for the width that shows every name.
 */
class SFeatureSpaceSegmentBar : public SPanel
{
public:
	/** A segment as the bar lays it out. */
	struct FSegment
	{
		TSharedRef<SWidget> Widget;
		/** Its width with its icon only, and with its name too. */
		float CompactWidth = 0.0f;
		float FullWidth = 0.0f;
		bool bActive = false;
	};

	SLATE_BEGIN_ARGS(SFeatureSpaceSegmentBar) {}
		/** Shown after the segments, always. */
		SLATE_ARGUMENT(TSharedPtr<SWidget>, Dropdown)
	SLATE_END_ARGS()

	SFeatureSpaceSegmentBar();
	virtual ~SFeatureSpaceSegmentBar() override;

	void Construct(const FArguments& InArgs);

	/** Replaces the segments. The dropdown stays, so a menu open from it stays open. */
	void SetSegments(TArray<FSegment> InSegments);

	/** Makes a segment, by its index in SetSegments, the active one, and none of the others. The widgets stay. */
	void SetActiveSegment(int32 Index);

	/** Whether the segments show their names, as last laid out. */
	bool ShowsNames() const { return bShowNames; }

	/** Which segments are shown at a width, and whether with their names: the rule above. */
	static TBitArray<> GetShownSegments(TConstArrayView<FSegment> Segments, float DropdownWidth, float Width, bool& bOutShowNames);

	// SWidget interface
	virtual void OnArrangeChildren(const FGeometry& AllottedGeometry, FArrangedChildren& ArrangedChildren) const override;
	virtual FVector2D ComputeDesiredSize(float LayoutScaleMultiplier) const override;
	virtual FChildren* GetChildren() override { return &Children; }
	// ~SWidget interface

private:
	TArray<FSegment> Segments;
	TSharedRef<SWidget> Dropdown;

	/** The segments, then the dropdown. */
	TSlotlessChildren<SWidget> Children;

	/** Decided as the bar is laid out, and read by the segments' names as they are next drawn. */
	mutable bool bShowNames = true;
};

/**
 * A Feature Space picker: the spaces one click away as a row of segments, then a dropdown with every space. Hidden without
 * spaces.
 *
 * The segments are the model's GetSegmentSpaces: the ones the user pinned, then the first listed, and the active one. Each
 * shows the space's icon and name, and selects it when clicked. Right-clicked, it offers Pin or Unpin, then what can be
 * done to its space (SpaceMenu::FillSpaceActions). The active space is always a segment, so those are always one
 * right-click away for it. A pinned space's icon has a small star on its top-right corner. When the row doesn't fit, see
 * SFeatureSpaceSegmentBar.
 *
 * It is given a signal of the model to show, as a host's picker shows the model of whichever pane its document tab shows.
 * For a single model, pass Writable(Model).
 */
class SFeatureSpacePicker : public SCompoundWidget
{
public:
	SLATE_BEGIN_ARGS(SFeatureSpacePicker) {}
		SLATE_SIGNAL(TSharedPtr<FFeatureSpaceModel>, Model)
	SLATE_END_ARGS()

	virtual ~SFeatureSpacePicker() override;

	void Construct(const FArguments& InArgs);

private:
	/** The size of a segment's icon, and the space between it and the name. */
	static constexpr float SegmentIconSize = 16.0f;
	static constexpr float SegmentNameGap = 4.0f;

	/** The star on a pinned space's icon: its size, and how far it is nudged past the icon's corner. */
	static constexpr float PinnedBadgeSize = 8.0f;
	static constexpr float PinnedBadgeOffset = 3.0f;

	/** Makes the segments again, if the spaces they show or the active space changed. */
	void UpdateSegments();

	TSharedRef<SWidget> MakeSegment(const FFeatureSpaceSummary& Space, const FText& Label);
	TSharedRef<SWidget> MakeSegmentContextMenu(const FFeatureSpaceRef& Space);

	/** The star on a pinned space's icon, or nothing for a space that isn't pinned. */
	static TSharedRef<SWidget> MakePinnedBadge(bool bPinned);

	TSharedPtr<FFeatureSpaceModel> GetShownModel() const;

	UE::Signals::TSignal<TSharedPtr<FFeatureSpaceModel>>::FPtr Model;

	TSharedPtr<SFeatureSpaceSegmentBar> SegmentBar;

	/** What the segments were last made from: the model, its segments and its active space. */
	TWeakPtr<FFeatureSpaceModel> BuiltModel;
	TArray<FFeatureSpaceSummary> BuiltSegments;
	FFeatureSpaceRef BuiltActive;
	bool bBuilt = false;

	// Computed from the model shown, and bound to the widgets as attributes. Kept here, as the attributes hold them weakly.
	UE::Signals::TSignal<EVisibility>::FPtr PickerVisibility;

	/** UpdateSegments, as Slate starts each frame, before it measures the widgets. */
	FDelegateHandle PreTickHandle;
};
}
