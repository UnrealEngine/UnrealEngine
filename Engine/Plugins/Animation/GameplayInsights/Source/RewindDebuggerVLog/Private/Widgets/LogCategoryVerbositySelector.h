// Copyright Epic Games, Inc. All Rights Reserved.
#pragma once

#include "Widgets/SCompoundWidget.h"
#include "Templates/SharedPointerFwd.h"
#include "Internationalization/Text.h"
#include "Styling/SlateTypes.h"
#include "Types/SlateEnums.h"
#include "Types/SlateStructs.h"
#include "UObject/NameTypes.h"
#include "VisualLogger/VisualLoggerCategoryFilter.h"
#include "RewindDebuggerVLogRuntimeTypes.h"

class ITableRow;
class SWidgetSwitcher;
class SSearchBox;
class SHeaderRow;
class STableViewBase;
template <typename ItemType> class SListView;
namespace ELogVerbosity { enum Type : uint8; }

namespace UE::RewindDebugger
{

/**
 * Per-row state for the controller-side SLogCategoryFilter list view.
 *
 * Mirrors the wire-format FVisualLoggerCategoryFilterPayload shape (FName + uint32 PackedState) but lives in the widget namespace so the Slate model is not bolted to the wire format.
 * Held only in TArray<TSharedPtr<FLogCategoryFilterRow>> AllCategories - not serialized, not GC-tracked, not a message-bus payload.
 * PackedState is decoded via UE::VisualLogger::FCategoryFilterPackedState for the per-column read callbacks.
 */
struct FLogCategoryFilterRow
{
	FName CategoryName;
	uint32 PackedState = UE::VisualLogger::FCategoryFilterPackedState::DefaultWord;

	/**
	 * False until ApplyDebuggerDataToRows has copied a remote snapshot or per-category response into PackedState.
	 * Replaces the old "Verbosity == UnknownVerbosity" sentinel; column callbacks gate their enable/checked states on this to avoid showing stale defaults before the first response lands.
	 */
	bool bSnapshotApplied = false;

	/**
	 * Project PackedState into the "recording verbosity" view shown by the Recording column.
	 * Returns UnknownVerbosity (ELogVerbosity::NumVerbosity) when the row has not yet been hydrated from a remote response, so the MakeVerbosityCell helper renders the "(unknown)" sentinel correctly.
	 * Otherwise: NoLogging when recording is off; the recording max verbosity when recording is on.
	 */
	ELogVerbosity::Type GetRecordingVerbosity() const
	{
		if (!bSnapshotApplied)
		{
			return UnknownVerbosity;
		}
		const UE::VisualLogger::FCategoryFilterPackedState State(PackedState);
		return State.ShouldRecord() ? State.GetRecordingMaxVerbosity() : ELogVerbosity::NoLogging;
	}
};

/**
 * Aggregate state of a per-category bit (ShouldRecord / RecordLabel / ShouldRender / RenderLabel) across the filtered category list.
 * Drives the tri-state column-header toggles.
 */
enum class ECategoryGroupState : uint8
{
	AllOff,
	Mixed,
	AllOn,
};

class SLogCategoryFilter : public SCompoundWidget
{
public:
	SLATE_BEGIN_ARGS(SLogCategoryFilter) {}
	SLATE_END_ARGS()

	void Construct(const FArguments& InArgs);
	void RefreshCategoryList();

private:
	[[nodiscard]] TSharedRef<ITableRow> OnGenerateRow(TSharedPtr<FLogCategoryFilterRow> InItem, const TSharedRef<STableViewBase>& InTable);

	[[nodiscard]] TSharedRef<SWidget> BuildContent();
	void BuildHeaderRow();
	void BuildSwitcher();
	void OnSearchTextChanged(const FText& InText);
	void MeasureCategoryColumnWidth();
	FOptionalSize GetTotalWidth() const;

	void SetUseVerbosityLevelFiltering(bool bEnable);
	void SetRecordingColumnVisibility(bool bVisible);

	/**
	 * Shared post-response handler used by every OnDataUpdated binding.
	 * Walks AllCategories, reads the cumulative VisualLoggerCategoryFiltersByName mirror, copies each per-category PackedState into Item->PackedState and flips Item->bSnapshotApplied,
	 * syncs the bUsingVerbosityFilterWhenRecording primary mirror, swaps the switcher to Ready, and refreshes the list view.
	 * Factored so the FSimpleDelegate single-slot nature of OnDataUpdated cannot cause a narrowly-bound callback (e.g. from SetUseVerbosityLevelFiltering)
	 * to silently swallow a snapshot response that was in-flight when the user toggled the primary.
	 */
	void ApplyDebuggerDataToRows();

	/** Bulk apply recording verbosity across the currently filtered subset. */
	void ApplyBulkRecordingVerbosity(ELogVerbosity::Type Verbosity);

	/** Bulk apply rendering verbosity across the currently filtered subset. */
	void ApplyBulkRenderingVerbosity(ELogVerbosity::Type Verbosity);

	/** Bulk enable / disable recording across the currently filtered subset. */
	void SetAllFilteredShouldRecord(bool bShouldRecord);

	/** Bulk enable / disable label recording across the currently filtered subset. */
	void SetAllFilteredShouldRecordLabel(bool bShouldRecordLabel);

	/** Bulk enable / disable rendering across the currently filtered subset. */
	void SetAllFilteredShouldRender(bool bShouldRender);

	/**
	 * Bulk enable / disable label rendering across the currently filtered subset.
	 * @todo enable once immediate label rendering is implemented
	 */
	//void SetAllFilteredShouldRenderLabel(bool bShouldRenderLabel);

	//~ Per-category recording-side control: remote-authoritative setters/getters paralleling SetCategoryRecordingVerbosity.
	//~ The verbosity setter already toggles ShouldRecord implicitly (NoLogging clears it); SetCategoryShouldRecord is the explicit path used by the per-row checkbox and the bulk Enable/Disable buttons.
	void SetCategoryShouldRecordLabel(FName CategoryName, bool bShouldRecordLabel) const;
	bool GetCategoryShouldRecordLabel(FName CategoryName) const;
	void SetCategoryShouldRecord(FName CategoryName, bool bShouldRecord) const;

	/** @return aggregated recording state for the filtered categories' subset. AllOn / AllOff are reached when every filtered row agrees; Mixed otherwise. An empty filtered set reports AllOff */
	ECategoryGroupState ComputeFilteredRecordingTriState() const;

	/** @return aggregated label recording state for the filtered categories' subset. AllOn / AllOff are reached when every filtered row agrees; Mixed otherwise. An empty filtered set reports AllOff */
	ECategoryGroupState ComputeFilteredRecordLabelTriState() const;

	/** @return aggregated display state for the filtered categories' subset. AllOn / AllOff are reached when every filtered row agrees; Mixed otherwise. An empty filtered set reports AllOff */
	ECategoryGroupState ComputeFilteredDisplayTriState() const;

	/**
	 * Build the scalability submenu populated from URewindDebuggerVLogSettings (Performance
	 * category) - per-project per-user toggles that mirror the UE.DebugDraw.*
	 * CVars. Returned widget is owned by the SComboButton that triggered it.
	 */
	[[nodiscard]] TSharedRef<SWidget> BuildScalabilityMenu();

	void SyncVerbosityLevels();

	/**
	 * Active-timer callback armed by SyncVerbosityLevels.
	 * Flips the switcher out of Waiting once SnapshotResponseTimeoutSeconds elapses without a snapshot response from the remote.
	 * Auto-unregisters as soon as the response lands (bSnapshotReceived flips on either the real response or this callback firing).
	 */
	EActiveTimerReturnType TickSnapshotTimeout(double InCurrentTime, float InDeltaTime);

	bool CanChangeCategoryVerbosity(FName InCategoryName) const;
	void SetCategoryRecordingVerbosity(FName InCategoryName, ELogVerbosity::Type InVerbosity) const;
	ELogVerbosity::Type GetCategoryRecordingVerbosity(FName InCategoryName) const;

	TSharedPtr<SSearchBox> SearchBox;
	TSharedPtr<SListView<TSharedPtr<FLogCategoryFilterRow>>> ListView;
	TSharedPtr<SWidgetSwitcher> Switcher;
	TSharedPtr<SHeaderRow> HeaderRow;
	FHeaderRowStyle HeaderRowStyle;
	FTableRowStyle RowStyle;

	TArray<TSharedPtr<FLogCategoryFilterRow>> AllCategories;
	TArray<TSharedPtr<FLogCategoryFilterRow>> FilteredCategories;
	TArray<TSharedPtr<ELogVerbosity::Type>> VerbosityOptions;
	FText SearchText;

	static constexpr float DefaultCategoryColumnWidth = 120.f;
	float CategoryColumnWidth = DefaultCategoryColumnWidth;

	bool bUsingVerbosityFilterWhenRecording = false;
	static constexpr int32 SwitcherSlotIndexForWaitingState = 0;
	static constexpr int32 SwitcherSlotIndexForReadyState = 1;
	static constexpr int32 SwitcherSlotIndexForNoConnectionState = 2;

	/**
	 * Grace period before SyncVerbosityLevels gives up on the remote and flips the switcher out of Waiting.
	 * 2.0s comfortably covers normal remote round-trips on local-network sessions while not making a non-responsive remote.
	 * Tick frequency is 0.25s - cheap and fine-grained enough that the banner shows up promptly after the deadline.
	 */
	static constexpr double SnapshotResponseTimeoutSeconds = 2.0;
	static constexpr float SnapshotTimeoutTickInterval = 0.25f;
};

} // UE::RewindDebugger

