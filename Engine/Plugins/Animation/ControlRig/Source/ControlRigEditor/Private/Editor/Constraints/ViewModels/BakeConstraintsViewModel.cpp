// Copyright Epic Games, Inc. All Rights Reserved.

#include "BakeConstraintsViewModel.h"

#include "ConstraintsManager.h"
#include "EditMode/ControlRigEditModeSettings.h"
#include "Editor/Constraints/ConstraintsUtils.h"
#include "ISequencer.h"
#include "List/ConstraintListItem.h"
#include "MovieScene.h"
#include "MovieSceneSequence.h"
#include "ScopedTransaction.h"
#include "Sequencer/EditModeAnimationUtil.h"
#include "Tools/ConstraintBaker.h"
#include "Transform/TransformConstraint.h"

#define LOCTEXT_NAMESPACE "BakeConstraintsViewModel"

namespace UE::ControlRigEditor::BakeDetail
{
static TOptional<TRange<FFrameNumber>> GetSequencePlaybackRange(const TSharedPtr<ISequencer>& InSequencer)
{
	const UMovieSceneSequence* Sequence = InSequencer ? InSequencer->GetFocusedMovieSceneSequence() : nullptr;
	const UMovieScene* MovieScene = Sequence ? Sequence->GetMovieScene() : nullptr;
	if (!MovieScene)
	{
		return {};
	}
	return MovieScene->GetPlaybackRange();
}
}

namespace UE::ControlRigEditor
{
FBakeConstraintsViewModel::FBakeConstraintsViewModel()
{
	// Restore the bake / quick-bake settings the user last used (persisted across sessions via the edit mode settings).
	const FControlRig_ConstraintsEditionRestoreState& RestoreState = UControlRigEditModeSettings::Get()->LastUIStates.ConstraintsEditionState;

	Settings = MakeShared<TStructOnScope<FBakingAnimationKeySettings>>();
	Settings->InitializeAs<FBakingAnimationKeySettings>(RestoreState.BakeSettings);

	QuickBakeSettings = MakeShared<TStructOnScope<FBakingAnimationKeySettings>>();
	QuickBakeSettings->InitializeAs<FBakingAnimationKeySettings>(RestoreState.QuickBakeSettings);
}

FBakeConstraintsViewModel::~FBakeConstraintsViewModel() = default;

void FBakeConstraintsViewModel::SetItemsToBake(TArray<TSharedPtr<FConstraintListItem>> InItemsToBake)
{
	ListItems = MoveTemp(InItemsToBake);
	OnListChangedDelegate.Broadcast();
}

TWeakPtr<ISequencer> FBakeConstraintsViewModel::GetSequencer() const
{
	return AnimationEditMode::GetSequencer();
}

bool FBakeConstraintsViewModel::CanBake() const
{
	return !ListItems.IsEmpty() && Settings.IsValid();
}

bool FBakeConstraintsViewModel::CanQuickBake() const
{
	return !ListItems.IsEmpty() && QuickBakeSettings.IsValid() && GetSequencer().IsValid();
}

void FBakeConstraintsViewModel::BakeSelected()
{
	if (!CanBake())
	{
		return;
	}

	TArray<UTickableTransformConstraint*> Constraints;
	Constraints.Reserve(ListItems.Num());
	for (const TSharedPtr<FConstraintListItem>& Item : ListItems)
	{
		if (UTickableTransformConstraint* TransformConstraint = Item.IsValid() ? Cast<UTickableTransformConstraint>(Item->Constraint.Get()) : nullptr)
		{
			Constraints.Add(TransformConstraint);
		}
	}

	if (Constraints.IsEmpty())
	{
		return;
	}

	FBakingAnimationKeySettings* BakeSettings = Settings->Get();

	const FScopedTransaction Transaction(LOCTEXT("BakeConstraints", "Bake Constraints"));
	FConstraintBaker::BakeMultiple(ConstraintsUtils::GetCurrentWorld(), Constraints, GetSequencer().Pin(), *BakeSettings);

	// Persist these settings so they are restored the next time a bake dialog is opened (including across sessions).
	UControlRigEditModeSettings* EditModeSettings = UControlRigEditModeSettings::Get();
	EditModeSettings->LastUIStates.ConstraintsEditionState.BakeSettings = *BakeSettings;
	EditModeSettings->SaveConfig();
}

void FBakeConstraintsViewModel::BakeAndDelete()
{
	if (!CanBake())
	{
		return;
	}

	UWorld* World = ConstraintsUtils::GetCurrentWorld();
	if (!World)
	{
		return;
	}

	const FScopedTransaction Transaction(LOCTEXT("BakeAndDeleteConstraints", "Bake And Delete Constraints"));

	BakeSelected();

	// Remove the constraints now that their effect has been baked into keys.
	FConstraintsManagerController& Controller = FConstraintsManagerController::Get(World);
	for (const TSharedPtr<FConstraintListItem>& Item : ListItems)
	{
		if (UTickableConstraint* Constraint = Item.IsValid() ? Item->Constraint.Get() : nullptr)
		{
			Controller.RemoveConstraint(Constraint);
		}
	}
}

void FBakeConstraintsViewModel::QuickBake()
{
	const TSharedPtr<ISequencer> Sequencer = GetSequencer().Pin();
	if (!Sequencer || !QuickBakeSettings.IsValid())
	{
		return;
	}

	UWorld* World = ConstraintsUtils::GetCurrentWorld();
	if (!World)
	{
		return;
	}

	// Quick Bake always spans the whole sequence, so bake against a copy whose range is the focused sequence's full
	// playback range rather than the (hidden) start / end frame fields.
	const FBakingAnimationKeySettings& QuickSettings = *QuickBakeSettings->Get();
	FBakingAnimationKeySettings BakeSettings = QuickSettings;
	if (const TOptional<TRange<FFrameNumber>> Range = BakeDetail::GetSequencePlaybackRange(Sequencer))
	{
		BakeSettings.StartFrame = Range->GetLowerBoundValue();
		BakeSettings.EndFrame = Range->GetUpperBoundValue();
	}

	const FScopedTransaction Transaction(LOCTEXT("QuickBakeConstraints", "Bake Constraints"));
	for (const TSharedPtr<FConstraintListItem>& Item : ListItems)
	{
		if (UTickableTransformConstraint* TransformConstraint = Item.IsValid() ? Cast<UTickableTransformConstraint>(Item->Constraint.Get()) : nullptr)
		{
			FConstraintBaker::Bake(World, TransformConstraint, Sequencer, BakeSettings, TOptional<TArray<FFrameNumber>>());
		}
	}

	// Persist the user-edited settings (not the auto-range copy, which is recomputed on every bake) so they are restored
	// the next time a quick bake is performed (including across sessions).
	UControlRigEditModeSettings* EditModeSettings = UControlRigEditModeSettings::Get();
	EditModeSettings->LastUIStates.ConstraintsEditionState.QuickBakeSettings = QuickSettings;
	EditModeSettings->SaveConfig();
}
}

#undef LOCTEXT_NAMESPACE
