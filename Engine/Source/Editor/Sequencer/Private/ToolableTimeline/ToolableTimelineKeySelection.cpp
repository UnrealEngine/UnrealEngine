// Copyright Epic Games, Inc. All Rights Reserved.

#include "ToolableTimelineKeySelection.h"
#include "CurveEditor.h"
#include "CurveEditorSelection.h"
#include "ISequencer.h"
#include "MouseInputData.h"
#include "MVVM/Selection/Selection.h"
#include "Sequencer.h"
#include "ToolableTimeline/ToolableTimelineUtils.h"
#include "ToolableTimeSliderController.h"

namespace UE::Sequencer::ToolableTimeline
{

bool FToolableTimelineKeySelection::AreSelectedKeySetsEqual(const TSet<FSequencerSelectedKey>& InA, const TSet<FSequencerSelectedKey>& InB)
{
	return InA.Num() == InB.Num() && InA.Includes(InB);
}

FToolableTimelineKeySelection::FToolableTimelineKeySelection(FToolableTimeline& InTimeline)
	: Timeline(InTimeline)
{
}

FToolableTimelineKeySelection::~FToolableTimelineKeySelection()
{
	Shutdown();
}

void FToolableTimelineKeySelection::Initialize()
{
	if (const TSharedPtr<FSequencer> Sequencer = Timeline.GetSequencer())
	{
		FSequencerSelection& SequencerSelection = Sequencer->GetSelection();
		SequencerKeySelectionChangedDelegate = SequencerSelection.KeySelection.OnChanged.AddRaw(this, &FToolableTimelineKeySelection::HandleSequencerKeySelectionChanged);

		if (const TSharedPtr<FCurveEditor> CurveEditor = Utils::GetSequencerCurveEditor(*Sequencer))
		{
			CurveEditorKeySelectionChangedDelegate = CurveEditor->GetSelection().OnSelectionChanged().AddRaw(this, &FToolableTimelineKeySelection::HandleCurveEditorKeySelectionChanged);
		}
	}
}

void FToolableTimelineKeySelection::Shutdown()
{
	if (const TSharedPtr<FSequencer> Sequencer = Timeline.GetSequencer())
	{
		if (const TSharedPtr<FCurveEditor> CurveEditor = Utils::GetSequencerCurveEditor(*Sequencer))
		{
			CurveEditor->GetSelection().OnSelectionChanged().Remove(CurveEditorKeySelectionChangedDelegate);
			CurveEditorKeySelectionChangedDelegate.Reset();
		}

		FSequencerSelection& SequencerSelection = Sequencer->GetSelection();
		SequencerSelection.KeySelection.OnChanged.Remove(SequencerKeySelectionChangedDelegate);
		SequencerKeySelectionChangedDelegate.Reset();
	}
}

void FToolableTimelineKeySelection::HandleSequencerKeySelectionChanged()
{
	if (bSyncDisabled || !IsSimpleView())
	{
		return;
	}
	TGuardValue<bool> Guard(bSyncDisabled, true);

	const TSet<FSequencerSelectedKey> NewSelectedKeys = BuildSelectedKeysFromSequencer();

	if (AreSelectedKeySetsEqual(NewSelectedKeys, SelectedKeys))
	{
		return;
	}

	SelectedKeys = NewSelectedKeys;

	const bool bHadHoveredKeys = !HoveredKeys.IsEmpty();
	const bool bHadPreview = !SelectionPreview.IsEmpty();

	HoveredKeys.Reset();
	SelectionPreview.Reset();

	if (bHadHoveredKeys || bHadPreview)
	{
		Timeline.GetTimeSliderController()->InvalidateKeyRendererCache();
	}

	SyncKeySelectionToCurveEditor();
}

void FToolableTimelineKeySelection::HandleCurveEditorKeySelectionChanged()
{
	if (bSyncDisabled || bIgnoreCurveEditorSelectionChanged || !IsSimpleView())
	{
		return;
	}
	TGuardValue<bool> Guard(bSyncDisabled, true);

	const TSet<FSequencerSelectedKey> NewSelectedKeys = BuildSelectedKeysFromCurveEditor();

	if (AreSelectedKeySetsEqual(NewSelectedKeys, SelectedKeys))
	{
		return;
	}

	SelectedKeys = NewSelectedKeys;

	const bool bHadHoveredKeys = !HoveredKeys.IsEmpty();
	const bool bHadPreview = !SelectionPreview.IsEmpty();

	HoveredKeys.Reset();
	SelectionPreview.Reset();

	if (bHadHoveredKeys || bHadPreview)
	{
		Timeline.GetTimeSliderController()->InvalidateKeyRendererCache();
	}

	SyncKeySelectionToSequencer();
}

TSet<FSequencerSelectedKey> FToolableTimelineKeySelection::BuildSelectedKeysFromSequencer() const
{
	TSet<FSequencerSelectedKey> OutKeys;

	const TSharedPtr<FSequencer> Sequencer = Timeline.GetSequencer();
	if (!Sequencer.IsValid())
	{
		return OutKeys;
	}

	const FKeySelection& SequencerKeySelection = Sequencer->GetSelection().KeySelection;

	for (const FKeyHandle KeyHandle : SequencerKeySelection)
	{
		if (const TViewModelPtr<FChannelModel> KeyModel = SequencerKeySelection.GetModelForKey(KeyHandle))
		{
			FSequencerSelectedKey SelectedKey;
			SelectedKey.WeakChannel = KeyModel;
			SelectedKey.Section = KeyModel->GetSection();
			SelectedKey.KeyHandle = KeyHandle;
			OutKeys.Add(SelectedKey);
		}
	}

	return OutKeys;
}

TSet<FSequencerSelectedKey> FToolableTimelineKeySelection::BuildSelectedKeysFromCurveEditor() const
{
	TSet<FSequencerSelectedKey> OutKeys;

	const TSharedPtr<ISequencer> Sequencer = Timeline.GetSequencer();
	if (!Sequencer.IsValid())
	{
		return OutKeys;
	}

	const TSharedPtr<FCurveEditor> CurveEditor = Utils::GetSequencerCurveEditor(*Sequencer);
	if (!CurveEditor.IsValid())
	{
		return OutKeys;
	}

	const TMap<FCurveModelID, FKeyHandleSet>& AllSelectedCurveKeys = CurveEditor->GetSelection().GetAll();

	for (const TPair<FCurveModelID, FKeyHandleSet>& Pair : AllSelectedCurveKeys)
	{
		FCurveModel* const CurveModel = CurveEditor->FindCurve(Pair.Key);
		if (!CurveModel)
		{
			continue;
		}

		const TSharedPtr<FChannelModel> ChannelModel = Utils::FindChannelModelForCurve(Timeline.AsShared(), *CurveModel);
		if (!ChannelModel.IsValid())
		{
			continue;
		}

		for (const FKeyHandle KeyHandle : Pair.Value.AsArray())
		{
			FSequencerSelectedKey SelectedKey;
			SelectedKey.WeakChannel = ChannelModel;
			SelectedKey.Section = ChannelModel->GetSection();
			SelectedKey.KeyHandle = KeyHandle;
			OutKeys.Add(SelectedKey);
		}
	}

	return OutKeys;
}

bool FToolableTimelineKeySelection::IsSelectionPreviewEqual(const TMap<FKeyHandle, ESelectionPreviewState>& InPreview) const
{
	if (SelectionPreview.Num() != InPreview.Num())
	{
		return false;
	}

	for (const TPair<FKeyHandle, ESelectionPreviewState>& Pair : SelectionPreview)
	{
		const ESelectionPreviewState* OtherState = InPreview.Find(Pair.Key);
		if (!OtherState || *OtherState != Pair.Value)
		{
			return false;
		}
	}

	return true;
}

bool FToolableTimelineKeySelection::HasAnySelectedKeys() const
{
	return !SelectedKeys.IsEmpty();
}

const TSet<FSequencerSelectedKey>& FToolableTimelineKeySelection::GetSelectedKeys() const
{
	return SelectedKeys;
}

bool FToolableTimelineKeySelection::ClearSelectedKeys(const bool bInSync)
{
	if (SelectedKeys.IsEmpty())
	{
		return false;
	}

	SelectedKeys.Reset();

	Timeline.GetTimeSliderController()->InvalidateKeyRendererCache();

	if (bInSync)
	{
		SyncSelectionToSequencerAndCurveEditor();
	}

	return true;
}

bool FToolableTimelineKeySelection::SetSelectedKeys(const TSet<FSequencerSelectedKey>& InKeys, const bool bInSync)
{
	if (AreSelectedKeySetsEqual(SelectedKeys, InKeys))
	{
		return false;
	}

	SelectedKeys = InKeys;

	Timeline.GetTimeSliderController()->InvalidateKeyRendererCache();

	if (bInSync)
	{
		SyncSelectionToSequencerAndCurveEditor();
	}

	return true;
}

bool FToolableTimelineKeySelection::AddSelectedKeys(const TSet<FSequencerSelectedKey>& InKeys, const bool bInSync)
{
	const int32 OldNum = SelectedKeys.Num();

	for (const FSequencerSelectedKey& Key : InKeys)
	{
		SelectedKeys.Add(Key);
	}

	if (SelectedKeys.Num() == OldNum)
	{
		return false;
	}

	Timeline.GetTimeSliderController()->InvalidateKeyRendererCache();

	if (bInSync)
	{
		SyncSelectionToSequencerAndCurveEditor();
	}

	return true;
}

bool FToolableTimelineKeySelection::HasAnyHoveredKeys() const
{
	return !HoveredKeys.IsEmpty();
}

const TSet<FSequencerSelectedKey>& FToolableTimelineKeySelection::GetHoveredKeys() const
{
	return HoveredKeys;
}

bool FToolableTimelineKeySelection::ClearHoveredKeys(const bool bInSync)
{
	if (HoveredKeys.IsEmpty())
	{
		return false;
	}

	HoveredKeys.Reset();

	Timeline.GetTimeSliderController()->InvalidateKeyRendererCache();

	if (bInSync)
	{
		SyncSelectionToSequencerAndCurveEditor();
	}

	return true;
}

bool FToolableTimelineKeySelection::SetHoveredKeys(const TSet<FSequencerSelectedKey>& InKeys)
{
	if (AreSelectedKeySetsEqual(HoveredKeys, InKeys))
	{
		return false;
	}

	HoveredKeys = InKeys;

	Timeline.GetTimeSliderController()->InvalidateKeyRendererCache();

	return true;
}

bool FToolableTimelineKeySelection::ClearSelectedAndHoveredKeys(const bool bInSync)
{
	const bool bSelectedChanged = !SelectedKeys.IsEmpty();
	const bool bHoveredChanged = !HoveredKeys.IsEmpty();
	const bool bPreviewChanged = !SelectionPreview.IsEmpty();

	if (!bSelectedChanged && !bHoveredChanged && !bPreviewChanged)
	{
		return false;
	}

	SelectedKeys.Reset();
	HoveredKeys.Reset();
	SelectionPreview.Reset();

	Timeline.GetTimeSliderController()->InvalidateKeyRendererCache();

	if (bInSync)
	{
		SyncSelectionToSequencerAndCurveEditor();
	}

	return true;
}

bool FToolableTimelineKeySelection::SetSelectedAndHoveredKeys(const TSet<FSequencerSelectedKey>& InSelectedKeys, const bool bInSync)
{
	const bool bSelectedChanged = !AreSelectedKeySetsEqual(SelectedKeys, InSelectedKeys);
	const bool bHoveredChanged = !AreSelectedKeySetsEqual(HoveredKeys, InSelectedKeys);
	const bool bPreviewChanged = !SelectionPreview.IsEmpty();

	if (!bSelectedChanged && !bHoveredChanged && !bPreviewChanged)
	{
		return false;
	}

	SelectedKeys = InSelectedKeys;
	HoveredKeys = InSelectedKeys;
	SelectionPreview.Reset();

	Timeline.GetTimeSliderController()->InvalidateKeyRendererCache();

	if (bInSync)
	{
		SyncSelectionToSequencerAndCurveEditor();
	}

	return true;
}

bool FToolableTimelineKeySelection::HasAnyPreviewSelectedKeys() const
{
	return !SelectionPreview.IsEmpty();
}

bool FToolableTimelineKeySelection::ClearSelectionPreview()
{
	if (SelectionPreview.IsEmpty())
	{
		return false;
	}

	SelectionPreview.Reset();

	Timeline.GetTimeSliderController()->InvalidateKeyRendererCache();

	return true;
}

bool FToolableTimelineKeySelection::SetSelectionPreview(const TMap<FKeyHandle, ESelectionPreviewState>& InPreview)
{
	if (IsSelectionPreviewEqual(InPreview))
	{
		return false;
	}

	SelectionPreview = InPreview;

	Timeline.GetTimeSliderController()->InvalidateKeyRendererCache();

	return true;
}

bool FToolableTimelineKeySelection::ResetHoveredKeysAndSelectionPreview()
{
	const bool bHoveredChanged = !HoveredKeys.IsEmpty();
	const bool bPreviewChanged = !SelectionPreview.IsEmpty();

	if (!bHoveredChanged && !bPreviewChanged)
	{
		return false;
	}

	HoveredKeys.Reset();
	SelectionPreview.Reset();

	Timeline.GetTimeSliderController()->InvalidateKeyRendererCache();

	return true;
}

bool FToolableTimelineKeySelection::IsKeySelected(const FSequencerSelectedKey& InKey) const
{
	return SelectedKeys.Contains(InKey);
}

bool FToolableTimelineKeySelection::IsKeySelected(const TViewModelPtr<IKeyExtension>& InOwner, const FKeyHandle InKey) const
{
	for (const FSequencerSelectedKey& Key : SelectedKeys)
	{
		if (Key.WeakChannel.Pin() == InOwner)
		{
			return Key.KeyHandle == InKey;
		}
	}
	return false;
}

bool FToolableTimelineKeySelection::IsKeyHovered(const FSequencerSelectedKey& InKey) const
{
	return HoveredKeys.Contains(InKey);
}

bool FToolableTimelineKeySelection::IsKeyHovered(const TViewModelPtr<IKeyExtension>& InOwner, const FKeyHandle InKey) const
{
	for (const FSequencerSelectedKey& Key : HoveredKeys)
	{
		if (Key.WeakChannel.Pin() == InOwner)
		{
			return Key.KeyHandle == InKey;
		}
	}
	return false;
}

ESelectionPreviewState FToolableTimelineKeySelection::GetKeyPreviewSelectionState(const FKeyHandle InKey) const
{
	const ESelectionPreviewState* KeySelectionPreview = SelectionPreview.Find(InKey);
	return KeySelectionPreview ? *KeySelectionPreview : ESelectionPreviewState::Undefined;
}

EKeySelectionPreviewState FToolableTimelineKeySelection::GetPreviewSelectionState(const TViewModelPtr<IKeyExtension>& InOwner, const FKeyHandle InKey) const
{
	const ESelectionPreviewState KeyPreviewSelectionState = GetKeyPreviewSelectionState(InKey);
	switch(KeyPreviewSelectionState)
	{
	default:
	case ESelectionPreviewState::Undefined: return EKeySelectionPreviewState::Undefined;
	case ESelectionPreviewState::Selected: return EKeySelectionPreviewState::Selected;
	case ESelectionPreviewState::NotSelected: return EKeySelectionPreviewState::NotSelected;
	}
}

bool FToolableTimelineKeySelection::SelectKeys(const TSet<FSequencerSelectedKey>& InKeys, const bool bInAddToSelection)
{
	bool bSelectionChanged = false;

	if (InKeys.IsEmpty())
	{
		bSelectionChanged |= ClearSelectedKeys(false);
		bSelectionChanged |= ClearHoveredKeys(false);
		bSelectionChanged |= ClearSelectionPreview();
	}
	else
	{
		if (bInAddToSelection)
		{
			bSelectionChanged |= AddSelectedKeys(InKeys, false);
		}
		else
		{
			bSelectionChanged |= SetSelectedKeys(InKeys, false);
		}

		bSelectionChanged |= SetHoveredKeys(InKeys);
	}

	if (bSelectionChanged)
	{
		Timeline.SyncSelectionToSequencerAndCurveEditor();
	}

	return bSelectionChanged;
}

bool FToolableTimelineKeySelection::SelectKeysUnderMouse(const FMouseInputData& InMouseInput, const bool bInAddToSelection)
{
	const TSharedRef<FToolableTimeSliderController> TimeSliderController = InMouseInput.Timeline->GetTimeSliderController();

	TSet<FSequencerSelectedKey> KeysUnderMouse;
	TimeSliderController->GetKeysUnderMouse(InMouseInput, InMouseInput.PointerEvent.GetScreenSpacePosition(), KeysUnderMouse);

	return SelectKeys(KeysUnderMouse, bInAddToSelection);
}

void FToolableTimelineKeySelection::SyncKeySelectionToSequencer()
{
	if (!IsSimpleView())
	{
		return;
	}
	TGuardValue<bool> Guard(bSyncDisabled, true);

	const TSharedPtr<FSequencer> Sequencer = Timeline.GetSequencer();
	if (!Sequencer.IsValid())
	{
		return;
	}

	FKeySelection& KeySelection = Sequencer->GetSelection().KeySelection;

	FKeySelection NewSelection;

	for (const FSequencerSelectedKey& SelectedKey : SelectedKeys)
	{
		if (const TSharedPtr<FChannelModel> ChannelModel = SelectedKey.WeakChannel.Pin())
		{
			NewSelection.Select(ChannelModel, SelectedKey.KeyHandle);
		}
	}

	const FSelectionEventSuppressor SuppressEvents(&Sequencer->GetSelection());

	KeySelection.ReplaceWith(MoveTemp(NewSelection));
}

void FToolableTimelineKeySelection::SyncKeySelectionToCurveEditor()
{
	if (!IsSimpleView())
	{
		return;
	}
	TGuardValue<bool> Guard(bSyncDisabled, true);

	const TSharedPtr<ISequencer> Sequencer = Timeline.GetSequencer();
	if (!Sequencer.IsValid())
	{
		return;
	}

	const TSharedPtr<FCurveEditor> CurveEditor = Utils::GetSequencerCurveEditor(*Sequencer);
	if (!CurveEditor.IsValid())
	{
		return;
	}

	// Always ensure the curve editor key selection change delegate is bound since it may not be available on initialization
	if (!CurveEditorKeySelectionChangedDelegate.IsValid())
	{
		CurveEditorKeySelectionChangedDelegate = CurveEditor->GetSelection().OnSelectionChanged().AddRaw(this, &FToolableTimelineKeySelection::HandleCurveEditorKeySelectionChanged);
	}

	TMap<TSharedPtr<FChannelModel>, TArray<FKeyHandle>> SelectedKeysByChannel;
	SelectedKeysByChannel.Reserve(SelectedKeys.Num());

	for (const FSequencerSelectedKey& SelectedKey : SelectedKeys)
	{
		const TSharedPtr<FChannelModel> ChannelModel = SelectedKey.WeakChannel.Pin();
		if (!ChannelModel.IsValid())
		{
			continue;
		}

		TArray<FKeyHandle>& Handles = SelectedKeysByChannel.FindOrAdd(ChannelModel);
		Handles.Add(SelectedKey.KeyHandle);
	}

	FCurveEditorSelection& CurveEditorSelection = CurveEditor->GetSelection();

	// Suspend Curve Editor model broadcasts while we mutate key selection so Sequencer's
	// deferred curve-tree/outliner sync does not re-enter us mid-update.
	CurveEditor->SuspendBroadcast();
	ON_SCOPE_EXIT
	{
		CurveEditor->ResumeBroadcast();
	};

	const FScopedIgnoreCurveEditorSelectionChanged IgnoreCurveEditorSelectionChanged(*this);
	const FScopedSelectionChangedEventSuppressor SuppressEvents(CurveEditorSelection);

	CurveEditorSelection.Clear();

	if (SelectedKeysByChannel.IsEmpty())
	{
		return;
	}

	for (const TPair<FCurveModelID, TUniquePtr<FCurveModel>>& Pair : CurveEditor->GetCurves())
	{
		FCurveModel* const CurveModel = Pair.Value.Get();
		if (!CurveModel)
		{
			continue;
		}

		const TSharedPtr<FChannelModel> ChannelModel = Utils::FindChannelModelForCurve(Timeline.AsShared(), *CurveModel);
		if (!ChannelModel.IsValid())
		{
			continue;
		}

		const TArray<FKeyHandle>* SelectedHandles = SelectedKeysByChannel.Find(ChannelModel);
		if (!SelectedHandles)
		{
			continue;
		}

		// The selection was just cleared, so "Toggle" behaves like "Add" here while still
		// bumping the selection serial / change broadcast under suppression.
		CurveEditorSelection.Toggle(Pair.Key, ECurvePointType::Key, *SelectedHandles);
	}
}

void FToolableTimelineKeySelection::SyncSelectionToSequencerAndCurveEditor()
{
	if (bSyncDisabled || !IsSimpleView())
	{
		return;
	}
	TGuardValue<bool> Guard(bSyncDisabled, true);

	SyncKeySelectionToSequencer();
	SyncKeySelectionToCurveEditor();
}

void FToolableTimelineKeySelection::ClearCurveEditorSelection() const
{
	const TSharedPtr<ISequencer> Sequencer = Timeline.GetSequencer();
	if (!Sequencer.IsValid())
	{
		return;
	}

	const TSharedPtr<FCurveEditor> CurveEditor = Utils::GetSequencerCurveEditor(*Sequencer);
	if (!CurveEditor.IsValid())
	{
		return;
	}

	CurveEditor->GetSelection().Clear();
}

bool FToolableTimelineKeySelection::IsSimpleView() const
{
	const TSharedPtr<FSequencer> Sequencer = Timeline.GetSequencer();
	return Sequencer.IsValid() && Sequencer->IsSimpleView();
}

} // namespace UE::Sequencer::ToolableTimeline
