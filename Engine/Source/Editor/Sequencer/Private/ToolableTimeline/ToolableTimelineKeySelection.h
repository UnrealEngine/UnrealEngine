// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "MVVM/Views/KeyRenderer.h"
#include "SequencerSelectedKey.h"
#include "SequencerSelectionPreview.h"

struct FFrameNumber;

namespace UE::Sequencer::ToolableTimeline
{

class FToolableTimeline;
struct FMouseInputData;

/**  */
class FToolableTimelineKeySelection : public IKeyRendererInterface
{
public:
	static bool AreSelectedKeySetsEqual(const TSet<FSequencerSelectedKey>& InA, const TSet<FSequencerSelectedKey>& InB);

	explicit FToolableTimelineKeySelection(FToolableTimeline& InTimeline);
	virtual ~FToolableTimelineKeySelection() override;

	/**  */
	void Initialize();

	/**  */
	void Shutdown();

	const TSet<FSequencerSelectedKey>& GetSelectedKeys() const;
	bool ClearSelectedKeys(const bool bInSync = true);
	bool SetSelectedKeys(const TSet<FSequencerSelectedKey>& InKeys, const bool bInSync = true);
	bool AddSelectedKeys(const TSet<FSequencerSelectedKey>& InKeys, const bool bInSync = true);

	const TSet<FSequencerSelectedKey>& GetHoveredKeys() const;
	bool ClearHoveredKeys(const bool bInSync = true);
	bool SetHoveredKeys(const TSet<FSequencerSelectedKey>& InKeys);

	bool ClearSelectedAndHoveredKeys(const bool bInSync = true);
	bool SetSelectedAndHoveredKeys(const TSet<FSequencerSelectedKey>& InSelectedKeys, const bool bInSync = true);

	bool ClearSelectionPreview();
	bool SetSelectionPreview(const TMap<FKeyHandle, ESelectionPreviewState>& InPreview);

	bool ResetHoveredKeysAndSelectionPreview();

	bool IsKeySelected(const FSequencerSelectedKey& InKey) const;
	bool IsKeyHovered(const FSequencerSelectedKey& InKey) const;

	ESelectionPreviewState GetKeyPreviewSelectionState(const FKeyHandle InKey) const;

	bool SelectKeys(const TSet<FSequencerSelectedKey>& InKeys, const bool bInAddToSelection = false);
	bool SelectKeysUnderMouse(const FMouseInputData& InMouseInput, const bool bInAddToSelection = false);

	void SyncSelectionToSequencerAndCurveEditor();

	//~ Begin IKeyRendererInterface

	virtual bool HasAnySelectedKeys() const override;
	virtual bool HasAnyPreviewSelectedKeys() const override;
	virtual bool HasAnyHoveredKeys() const override;

	virtual bool IsKeySelected(const TViewModelPtr<IKeyExtension>& InOwner, const FKeyHandle InKey) const override;
	virtual bool IsKeyHovered(const TViewModelPtr<IKeyExtension>& InOwner, const FKeyHandle InKey) const override;

	virtual EKeySelectionPreviewState GetPreviewSelectionState(const TViewModelPtr<IKeyExtension>& InOwner, const FKeyHandle InKey) const override;

	//~ End IKeyRendererInterface

private:
	class FScopedIgnoreCurveEditorSelectionChanged
	{
	public:
		explicit FScopedIgnoreCurveEditorSelectionChanged(FToolableTimelineKeySelection& InOwner)
			: Owner(InOwner)
		{
			++Owner.IgnoreCurveEditorSelectionChangedCount;
			Owner.bIgnoreCurveEditorSelectionChanged = true;
		}

		~FScopedIgnoreCurveEditorSelectionChanged()
		{
			const int32 NewCount = --Owner.IgnoreCurveEditorSelectionChangedCount;
			check(NewCount >= 0);

			if (NewCount == 0)
			{
				Owner.bIgnoreCurveEditorSelectionChanged = false;
			}
		}

	private:
		FToolableTimelineKeySelection& Owner;
	};

	void HandleSequencerKeySelectionChanged();
	void HandleCurveEditorKeySelectionChanged();

	TSet<FSequencerSelectedKey> BuildSelectedKeysFromSequencer() const;
	TSet<FSequencerSelectedKey> BuildSelectedKeysFromCurveEditor() const;

	bool IsSelectionPreviewEqual(const TMap<FKeyHandle, ESelectionPreviewState>& InPreview) const;

	void ClearCurveEditorSelection() const;

	void SyncKeySelectionToSequencer();
	void SyncKeySelectionToCurveEditor();

	bool IsSimpleView() const;

	FToolableTimeline& Timeline;

	bool bSyncDisabled = false;
	bool bIgnoreCurveEditorSelectionChanged = false;
	int32 IgnoreCurveEditorSelectionChangedCount = 0;

	TSet<FSequencerSelectedKey> SelectedKeys;
	TSet<FSequencerSelectedKey> HoveredKeys;
	TMap<FKeyHandle, ESelectionPreviewState> SelectionPreview;
	
	FDelegateHandle CurveEditorKeySelectionChangedDelegate;
	FDelegateHandle SequencerKeySelectionChangedDelegate;
};

} // namespace UE::Sequencer::ToolableTimeline
