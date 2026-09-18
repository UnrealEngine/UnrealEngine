// Copyright Epic Games, Inc. All Rights Reserved.
#include "Tools/ControlRigPoseController.h"

#include "ControlRig.h"
#include "IControlRigObjectBinding.h"
#include "Rigs/RigHierarchy.h"
#include "Rigs/RigHierarchyElements.h"
#include "Tools/EvaluateSequencerTools.h"
#include "Sequencer/ControlRigSelectedKeys.h"
#include "Sequencer/ControlRigKeyTangentTransfer.h"
#include "Sequencer/ControlRigSequencerHelpers.h"
#include "Sequencer/ControlRigParameterTrackEditor.h"
#include "Sequencer/MovieSceneControlRigParameterTrack.h"
#include "Sequencer/MovieSceneControlRigParameterSection.h"
#include "EditMode/ControlRigEditMode.h"
#include "ISequencer.h"
#include "MovieSceneSequence.h"
#include "MovieSceneToolHelpers.h"
#include "SequencerBakingSetupRestore.h"
#include "ScopedTransaction.h"
#include "Misc/ScopeExit.h"

#define LOCTEXT_NAMESPACE "ControlRigPoseController"

void FControlRigPoseController::Reset()
{
	Entries.Reset();
}

void FControlRigPoseController::SavePose(UControlRig* InControlRig, bool bUseAll, bool bSaveValues)
{
	if (!InControlRig)
	{
		return;
	}
	Reset();
	const int32 EntryIndex = AddEntry(TOptional<FFrameNumber>());
	SaveEntryPose(EntryIndex, InControlRig, bUseAll, bSaveValues);
}

void FControlRigPoseController::PastePose(UControlRig* InControlRig, bool bDoKey, bool bDoMirror, bool bDoAdditive, const TSet<FName>* InSelectedControls)
{
	PasteAllEntries(InControlRig, bDoKey, bDoMirror, bDoAdditive, FFrameRate(), InSelectedControls);
}

void FControlRigPoseController::SelectControls(UControlRig* InControlRig, bool bDoMirror, bool bClearSelection)
{
	if (!InControlRig || Entries.Num() == 0)
	{
		return;
	}

	const bool bSelect = true;
	const bool bUndo = true;

	if (bClearSelection)
	{
		InControlRig->ClearControlSelection(bUndo);
	}

	const TArray<FName> Controls = Entries[0].Pose.GetControlNames();
	FControlRigControlPose TempPose;
	if (bDoMirror)
	{
		TempPose.SavePose(InControlRig, true, false /*bSaveValues*/);
	}

	for (const FName& Name : Controls)
	{
		if (bDoMirror)
		{
			if (FRigControlElement* ControlElement = InControlRig->GetHierarchy()->Find<FRigControlElement>(FRigElementKey(Name, ERigElementType::Control)))
			{
				if (ControlElement->IsAnimationChannel())
				{
					continue;
				}
			}
			FRigControlCopy* CopyRigControl = MirrorTable.GetControl(InControlRig, TempPose, Name, bDoMirror);
			InControlRig->SelectControl(CopyRigControl ? CopyRigControl->Name : Name, bSelect, bUndo);
		}
		else
		{
			InControlRig->SelectControl(Name, bSelect, bUndo);
		}
	}
}

int32 FControlRigPoseController::AddEntry(const TOptional<FFrameNumber>& InFrame)
{
	const int32 EntryIndex = Entries.AddDefaulted();
	Entries[EntryIndex].Frame = InFrame;
	return EntryIndex;
}

void FControlRigPoseController::SaveEntryPose(int32 EntryIndex, UControlRig* InControlRig, bool bUseAll, bool bSaveValues)
{
	if (!InControlRig || !Entries.IsValidIndex(EntryIndex))
	{
		return;
	}
	Entries[EntryIndex].Pose.SavePose(InControlRig, bUseAll, bSaveValues);
}

void FControlRigPoseController::SaveEntryPose(int32 EntryIndex, UControlRig* InControlRig, const TSet<FName>& InControlNames, bool bSaveValues)
{
	if (!InControlRig || !Entries.IsValidIndex(EntryIndex))
	{
		return;
	}
	Entries[EntryIndex].Pose.SavePose(InControlRig, InControlNames, bSaveValues);
}

void FControlRigPoseController::SetEntryChannelMask(int32 EntryIndex, const FName& ControlName, EControlRigContextChannelToKey Mask)
{
	if (!Entries.IsValidIndex(EntryIndex))
	{
		return;
	}
	EControlRigContextChannelToKey& Existing = Entries[EntryIndex].ChannelMask.FindOrAdd(ControlName, EControlRigContextChannelToKey::None);
	Existing |= Mask;
}

void FControlRigPoseController::PasteAllEntries(UControlRig* InControlRig, bool bDoKey, bool bDoMirror, bool bDoAdditive, FFrameRate InTickResolution, const TSet<FName>* InSelectedControls)
{
	if (!InControlRig)
	{
		return;
	}

	for (FControlRigPoseAtFrame& Entry : Entries)
	{
		if (bDoAdditive == false)
		{
			PasteEntry(Entry, InControlRig, bDoKey, bDoMirror, InTickResolution, InSelectedControls);
		}
		else
		{
			//paste-mode additive: blend the stored pose on top of the current pose, as UControlRigPoseAsset does
			FControlRigControlPose TempPose;
			TempPose.SavePose(InControlRig, true);
			Entry.Pose.BlendWithInitialPoses(TempPose, InControlRig, bDoKey, bDoMirror, 1.0f, bDoAdditive);
			InControlRig->Evaluate_AnyThread();
			Entry.Pose.BlendWithInitialPoses(TempPose, InControlRig, bDoKey, bDoMirror, 1.0f, bDoAdditive);
		}
	}
}

void FControlRigPoseController::BuildMirrorNameMap(UControlRig* InControlRig, const TArray<FName>& InNames, TMap<FName, FName>& OutMirrorNames)
{
	OutMirrorNames.Reset();
	if (!InControlRig)
	{
		return;
	}
	FControlRigControlPose TempPose;
	TempPose.SavePose(InControlRig, true, false /*bSaveValues*/);
	for (const FName& Name : InNames)
	{
		FRigControlCopy* CopyRigControl = MirrorTable.GetControl(InControlRig, TempPose, Name, true /*bDoMirror*/);
		OutMirrorNames.Add(Name, CopyRigControl ? CopyRigControl->Name : Name);
	}
}

void FControlRigPoseController::PasteEntry(FControlRigPoseAtFrame& Entry, UControlRig* InControlRig, bool bDoKey, bool bDoMirror, FFrameRate InTickResolution, const TSet<FName>* InSelectedControls)
{
	//fast path for mirror-on-keys entries (a channel mask + a real key time + a live track editor): apply the pose
	//with keying suppressed, then key the whole frame in one batched pass instead of per-control - see PasteEntryBatched
	if (bDoKey && Entry.ChannelMask.Num() > 0 && Entry.Frame.IsSet() && FControlRigParameterTrackEditor::CurrentEditor != nullptr)
	{
		PasteEntryBatched(Entry, InControlRig, bDoMirror, InTickResolution);
		return;
	}

	FControlRigPastePoseContext PasteContext;
	PasteContext.SharedMirrorTable = &MirrorTable;
	if (Entry.ChannelMask.Num() > 0)
	{
		PasteContext.ChannelMask = &Entry.ChannelMask;
	}
	else
	{
		PasteContext.SelectedControls = InSelectedControls;
	}
	//only entries with a frame key at a specific time; the caller supplies the tick resolution in that case
	if (Entry.Frame.IsSet())
	{
		PasteContext.LocalTimeSeconds = (float)InTickResolution.AsSeconds(FFrameTime(Entry.Frame.GetValue()));
	}

	//paste twice with an evaluate between, as FControlRigControlPose::PastePose does, so dependent controls resolve
	Entry.Pose.PastePoseInternal(InControlRig, bDoKey, bDoMirror, Entry.Pose.CopyOfControls, PasteContext);
	InControlRig->Evaluate_AnyThread();
	Entry.Pose.PastePoseInternal(InControlRig, bDoKey, bDoMirror, Entry.Pose.CopyOfControls, PasteContext);
}

void FControlRigPoseController::PasteEntryBatched(FControlRigPoseAtFrame& Entry, UControlRig* InControlRig, bool bDoMirror, FFrameRate InTickResolution)
{
	URigHierarchy* Hierarchy = InControlRig->GetHierarchy();
	if (!Hierarchy)
	{
		return;
	}

	//the double paste (with an intervening solve) is only needed to resolve parent-dependent values; mirroring only
	//ever sets the local transform, so a single paste suffices unless a target control is in a non-default space
	bool bHasSpaceSwitchedTarget = false;
	for (const TPair<FName, EControlRigContextChannelToKey>& ControlPair : Entry.ChannelMask)
	{
		const FRigElementKey Key(ControlPair.Key, ERigElementType::Control);
		if (Hierarchy->GetActiveParent(Key) != Hierarchy->GetDefaultParentKey())
		{
			bHasSpaceSwitchedTarget = true;
			break;
		}
	}

	//apply the mirrored pose with keying suppressed (no per-control auto-key fan-out, no additive per-control solve)
	FControlRigPastePoseContext PasteContext;
	PasteContext.SharedMirrorTable = &MirrorTable;
	PasteContext.ChannelMask = &Entry.ChannelMask;
	PasteContext.bSuppressAutoKey = true;
	if (Entry.Frame.IsSet())
	{
		PasteContext.LocalTimeSeconds = (float)InTickResolution.AsSeconds(FFrameTime(Entry.Frame.GetValue()));
	}

	Entry.Pose.PastePoseInternal(InControlRig, /*bDoKey*/false, bDoMirror, Entry.Pose.CopyOfControls, PasteContext);
	if (bHasSpaceSwitchedTarget)
	{
		InControlRig->Evaluate_AnyThread();
		Entry.Pose.PastePoseInternal(InControlRig, /*bDoKey*/false, bDoMirror, Entry.Pose.CopyOfControls, PasteContext);
	}

	//additive rigs only apply stored control values during a solve; ensure current values reflect the pose before keying
	if (InControlRig->IsAdditive())
	{
		InControlRig->Evaluate_AnyThread();
	}

	UObject* BoundObject = nullptr;
	if (const TSharedPtr<IControlRigObjectBinding> Binding = InControlRig->GetObjectBinding())
	{
		BoundObject = Binding->GetBoundObject();
	}
	if (!BoundObject)
	{
		return;
	}

	const FName RigName(*InControlRig->GetName());
	const float LocalTimeSeconds = Entry.Frame.IsSet() ? (float)InTickResolution.AsSeconds(FFrameTime(Entry.Frame.GetValue())) : FLT_MAX;

	//key the whole frame in one batched pass: group targets by channel mask (the batch API keys one mask per call),
	//then one AddControlKeys call per group - one Modify() per section and a single hierarchy walk, vs a walk per control
	TMap<uint32, TArray<FControlRigKeyAddParams>> ParamsByMask;
	for (const TPair<FName, EControlRigContextChannelToKey>& ControlPair : Entry.ChannelMask)
	{
		if (FRigControlElement* ControlElement = InControlRig->FindControl(ControlPair.Key))
		{
			FControlRigKeyAddParams Param;
			Param.RigControlName = ControlPair.Key;
			Param.ControlElement = ControlElement;
			ParamsByMask.FindOrAdd((uint32)ControlPair.Value).Add(Param);
		}
	}

	for (TPair<uint32, TArray<FControlRigKeyAddParams>>& MaskGroup : ParamsByMask)
	{
		FControlRigParameterTrackEditor::CurrentEditor->AddControlKeys(BoundObject, InControlRig, RigName,
			MaskGroup.Value, (EControlRigContextChannelToKey)MaskGroup.Key, ESequencerKeyMode::ManualKeyForced, LocalTimeSeconds);
	}
}

void FControlRigPoseController::MirrorControls(const TArray<UControlRig*>& InAllControlRigs, const TArray<UControlRig*>& InSelectedControlRigs, const TSharedPtr<ISequencer>& InSequencer,
	bool bMirrorUnselected, bool bMirrorOnKeys, bool bAtCurrentTime, bool bCopyTangents, bool bFlipTangents)
{
	FControlRigSelectedKeysResult Keys;
	if (bMirrorOnKeys && InSequencer.IsValid() && InAllControlRigs.Num() > 0)
	{
		Keys = FControlRigSelectedKeys::Gather(InSequencer, InAllControlRigs);
	}

	const bool bHasKeys = Keys.HasAnyKeys();
	if (!bHasKeys && InSelectedControlRigs.Num() == 0)
	{
		return;
	}

	const FText TransactionText = bMirrorUnselected
		? LOCTEXT("MirrorUnselectedControls", "Mirror Unselected Controls")
		: LOCTEXT("MirrorSelectedControls", "Mirror Selected Controls");
	FScopedTransaction ScopedTransaction(TransactionText, !GIsTransacting);

	//mirrors a single rig's current pose (the legacy behavior); used for rigs that have selected controls but no selected keys
	auto MirrorCurrentPose = [bMirrorUnselected](UControlRig* ControlRig)
	{
		if (!ControlRig)
		{
			return;
		}
		ControlRig->Modify();
		FControlRigPoseController Controller;
		if (!bMirrorUnselected)
		{
			Controller.SavePose(ControlRig, /*bUseAll*/true);
			Controller.PastePose(ControlRig, /*bDoKey*/false, /*bDoMirror*/true);
		}
		else
		{
			Controller.SavePose(ControlRig, /*bUseAll*/false);
			Controller.SelectControls(ControlRig, /*bDoMirror*/true); //select mirrored controls
			Controller.PastePose(ControlRig, /*bDoKey*/false, /*bDoMirror*/true); //paste it
			Controller.SelectControls(ControlRig, /*bDoMirror*/false); //put selection back
		}
	};

	if (bHasKeys)
	{
		MirrorControlsOnKeys(InAllControlRigs, InSequencer, Keys, bMirrorUnselected, bAtCurrentTime, bCopyTangents, bFlipTangents);
	}

	//rigs that have selected controls but no selected keys still mirror their current pose, so a mixed selection
	//(some rigs keyed, others only control-selected) mirrors every rig rather than silently skipping the un-keyed ones
	for (UControlRig* ControlRig : InSelectedControlRigs)
	{
		if (ControlRig && !Keys.HasKeysForRig(ControlRig))
		{
			MirrorCurrentPose(ControlRig);
		}
	}
}

void FControlRigPoseController::MirrorControlsOnKeys(const TArray<UControlRig*>& InControlRigs, const TSharedPtr<ISequencer>& InSequencer,
	const FControlRigSelectedKeysResult& InKeys, bool bMirrorUnselected, bool bAtCurrentTime, bool bCopyTangents, bool bFlipTangents)
{
	if (!InSequencer.IsValid() || !InKeys.HasAnyKeys())
	{
		return;
	}

	const FFrameRate TickResolution = InSequencer->GetFocusedTickResolution();
	const FFrameNumber CurrentFrame = InSequencer->GetLocalTime().Time.FrameNumber;

	//keys are written via FRigControlModifiedContext::LocalTime (seconds stored as float); replicate the
	//track editor's seconds->frame rounding so the tangent pass looks the key up at exactly where it landed
	auto ResolveKeyFrame = [TickResolution](FFrameNumber InFrame) -> FFrameNumber
	{
		const float Seconds = (float)TickResolution.AsSeconds(FFrameTime(InFrame));
		return TickResolution.AsFrameTime((double)Seconds).RoundToFrame();
	};

	//for the "at current time" option, anchor the earliest selected key (across all rigs) to the current time
	FFrameNumber EarliestFrame;
	bool bEarliestSet = false;
	if (bAtCurrentTime)
	{
		for (const TPair<UControlRig*, TMap<FFrameNumber, TMap<FName, EControlRigContextChannelToKey>>>& RigPair : InKeys.RigToFrameToControlMask)
		{
			for (const TPair<FFrameNumber, TMap<FName, EControlRigContextChannelToKey>>& FramePair : RigPair.Value)
			{
				if (!bEarliestSet || FramePair.Key < EarliestFrame)
				{
					EarliestFrame = FramePair.Key;
					bEarliestSet = true;
				}
			}
		}
	}

	//tangent copying is a separate pass: capture before the paste (it may overwrite source keys), apply after
	FControlRigKeyTangentTransfer TangentTransfer;

	{
		//suppress per-frame broadcasts, path-tracer invalidation, gizmo/pose refresh ("flashing") and spawnable
		//churn while we sample many frames; these restore before the final ForceEvaluate below refreshes the UI
		FControlRigEditMode::FTurnOffPosePoseUpdate TurnOffPoseUpdate;
		FAllSpawnableRestoreState SpawnableRestoreState(InSequencer->GetSharedPlaybackState());
		TSharedPtr<ISequencer> SequencerForBaking = InSequencer;
		UE::Sequencer::FSequencerBakingSetupRestore BakingSetupRestore(SequencerForBaking);
		InSequencer->EnterSilentMode();
		ON_SCOPE_EXIT{ InSequencer->ExitSilentMode(); };

		for (UControlRig* ControlRig : InControlRigs)
		{
			if (!ControlRig)
			{
				continue;
			}
			const TMap<FFrameNumber, TMap<FName, EControlRigContextChannelToKey>>* Frames = InKeys.RigToFrameToControlMask.Find(ControlRig);
			if (!Frames || Frames->Num() == 0)
			{
				continue;
			}
			ControlRig->Modify();

			//gather all of the rig's parameter sections so tangent copying searches them (a selected key, and the
			//key the paste writes, can live in any section when layered/additive sections are used)
			TArray<UMovieSceneControlRigParameterSection*> RigSections;
			if (bCopyTangents)
			{
				if (UMovieSceneSequence* FocusedSequence = InSequencer->GetFocusedMovieSceneSequence())
				{
					if (UMovieSceneControlRigParameterTrack* Track = FControlRigSequencerHelpers::FindControlRigTrack(FocusedSequence, ControlRig))
					{
						for (UMovieSceneSection* SectionObject : Track->GetAllSections())
						{
							if (UMovieSceneControlRigParameterSection* ParameterSection = Cast<UMovieSceneControlRigParameterSection>(SectionObject))
							{
								RigSections.Add(ParameterSection);
							}
						}
					}
				}
			}

			FControlRigPoseController Controller;

			//gather the keyed controls and map each to its mirror counterpart; save only that set (keyed +
			//counterparts) instead of the whole rig - SavePose evaluates once per space-switched control, so
			//snapshotting only what we mirror is the dominant per-frame saving
			TSet<FName> KeyedControls;
			for (const TPair<FFrameNumber, TMap<FName, EControlRigContextChannelToKey>>& FramePair : *Frames)
			{
				for (const TPair<FName, EControlRigContextChannelToKey>& ControlPair : FramePair.Value)
				{
					KeyedControls.Add(ControlPair.Key);
				}
			}
			TMap<FName, FName> MirrorNames;
			Controller.BuildMirrorNameMap(ControlRig, KeyedControls.Array(), MirrorNames);

			//the paste needs both the target controls and the counterparts it reads values from
			TSet<FName> ControlsToSave = KeyedControls;
			for (const TPair<FName, FName>& NamePair : MirrorNames)
			{
				ControlsToSave.Add(NamePair.Value);
			}

			bool bFirstFrame = true;
			for (const TPair<FFrameNumber, TMap<FName, EControlRigContextChannelToKey>>& FramePair : *Frames)
			{
				const FFrameNumber SourceFrame = FramePair.Key;
				//where the mirrored key is written: the original key time, or offset from the current time
				const FFrameNumber DestFrame = (bAtCurrentTime && bEarliestSet) ? (CurrentFrame + (SourceFrame - EarliestFrame)) : SourceFrame;

				//evaluate the rig at the original key time (lightweight; no playhead move) so the captured pose is the pose at that key
				UE::AIE::FEvalHelpers::EvaluateControlRigAtFrame(InSequencer.Get(), ControlRig, SourceFrame, /*bDoubleEvaluate*/bFirstFrame);
				bFirstFrame = false;

				const int32 EntryIndex = Controller.AddEntry(DestFrame);
				Controller.SaveEntryPose(EntryIndex, ControlRig, ControlsToSave);
				for (const TPair<FName, EControlRigContextChannelToKey>& ControlPair : FramePair.Value)
				{
					const FName TargetControl = bMirrorUnselected ? MirrorNames.FindRef(ControlPair.Key) : ControlPair.Key;
					if (TargetControl != NAME_None)
					{
						Controller.SetEntryChannelMask(EntryIndex, TargetControl, ControlPair.Value);
						if (bCopyTangents && RigSections.Num() > 0)
						{
							TangentTransfer.CaptureSource(ControlRig, RigSections, ControlPair.Key, SourceFrame, TargetControl, ResolveKeyFrame(DestFrame), ControlPair.Value);
						}
					}
				}
			}

			Controller.PasteAllEntries(ControlRig, /*bDoKey*/true, /*bDoMirror*/true, /*bDoAdditive*/false, TickResolution);
		}

		//apply the copied tangents to the freshly created mirrored keys
		if (bCopyTangents)
		{
			TangentTransfer.ApplyToDest(bFlipTangents);
		}
	}

	//the playhead never moved (we sampled via EvaluateControlRigAtFrame, not the playhead); refresh the rig at
	//the user's current time now that the suppression scopes have been restored
	InSequencer->ForceEvaluate();
}

#undef LOCTEXT_NAMESPACE
