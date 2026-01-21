// Copyright Epic Games, Inc. All Rights Reserved.

#include "MVVM/ViewModels/SectionOutlinerModel.h"
#include "MVVM/ViewModels/SectionModel.h"
#include "MVVM/ViewModels/TrackModel.h"
#include "MVVM/ViewModels/SequencerEditorViewModel.h"
#include "MVVM/ViewModels/SequenceModel.h"
#include "MVVM/ViewModels/ChannelModel.h"
#include "MVVM/ViewModels/ObjectBindingModel.h"
#include "MVVM/Extensions/ITrackExtension.h"
#include "MVVM/ViewModels/OutlinerColumns/OutlinerColumnTypes.h"
#include "MVVM/Views/SOutlinerItemViewBase.h"
#include "MVVM/Views/SSequencerKeyNavigationButtons.h"
#include "ISequencerModule.h"
#include "ISequencer.h"
#include "ISequencerSection.h"
#include "ISequencerTrackEditor.h"
#include "MovieSceneSection.h"
#include "MovieSceneTrack.h"
#include "Modules/ModuleManager.h"
#include "SequencerCommonHelpers.h"
#include "Widgets/SNullWidget.h"
#include "Decorations/MovieSceneMuteSoloDecoration.h"

namespace UE
{
namespace Sequencer
{

namespace
{
	// Helper function to check if a view model has any keyable areas
	bool ViewModelHasKeyableAreas(const FViewModel& ViewModel)
	{
		for (TSharedPtr<FChannelGroupModel> ChannelGroup : ViewModel.GetDescendantsOfType<FChannelGroupModel>())
		{
			for (const TWeakViewModelPtr<FChannelModel>& WeakChannel : ChannelGroup->GetChannels())
			{
				if (TViewModelPtr<FChannelModel> Channel = WeakChannel.Pin())
				{
					if (Channel->GetKeyArea())
					{
						return true;
					}
				}
			}
		}
		return false;
	}
}

UE_SEQUENCER_DEFINE_CASTABLE(FSectionOutlinerModel);

FSectionOutlinerModel::FSectionOutlinerModel(UMovieSceneSection* InSection, TSharedPtr<FSectionModel> InSectionModel)
	: TopLevelChannelList(FTrackModel::GetTopLevelChannelGroupType())
	, WeakSection(InSection)
	, WeakSectionModel(InSectionModel)
{
	RegisterChildList(&TopLevelChannelList);
	RegisterChildList(&SectionModelList);
}

FSectionOutlinerModel::~FSectionOutlinerModel()
{
}

void FSectionOutlinerModel::OnConstruct()
{
	UMovieSceneSection* Section = WeakSection.Get();
	if (Section && Section->GetTypedOuter<UMovieSceneTrack>())
	{
		TSharedPtr<FSequenceModel> SequenceModel = FindAncestorOfType<FSequenceModel>();
		if (SequenceModel)
		{
			TSharedPtr<ISequencer> Sequencer = SequenceModel->GetSequencer();
			if (Sequencer)
			{
				TrackEditor = Sequencer->GetTrackEditor(Section->GetTypedOuter<UMovieSceneTrack>());
			}
		}
	}
}

FViewModelChildren FSectionOutlinerModel::GetTrackAreaChildren()
{
	return GetChildrenForList(&SectionModelList);
}

TSharedPtr<FSectionModel> FSectionOutlinerModel::GetSectionModel() const
{
	return WeakSectionModel.Pin();
}

UMovieSceneTrack* FSectionOutlinerModel::GetTrack() const
{
	if (UMovieSceneSection* Section = WeakSection.Get())
	{
		return Section->GetTypedOuter<UMovieSceneTrack>();
	}
	return nullptr;
}

/*-----------------------------------------------------------------------------
	FOutlinerItemModel
-----------------------------------------------------------------------------*/

void FSectionOutlinerModel::BuildContextMenu(FMenuBuilder& MenuBuilder)
{
	const TSharedPtr<FSequencerEditorViewModel> EditorViewModel = GetEditor();
	if (!EditorViewModel.IsValid())
	{
		return;
	}

	const TSharedPtr<FSequencer> Sequencer = EditorViewModel->GetSequencerImpl();
	if (!Sequencer.IsValid())
	{
		return;
	}

	UMovieSceneSection* Section = WeakSection.Get();
	if (!IsValid(Section))
	{
		return;
	}

	TArray<TWeakObjectPtr<>> WeakSections;
	WeakSections.Add(Section);
	SequencerHelpers::BuildEditSectionMenu(Sequencer, WeakSections, MenuBuilder, true);

	if (const TViewModelPtr<FChannelGroupModel> ChannelGroup = TopLevelChannelList.GetHead().ImplicitCast())
	{
		ChannelGroup->BuildChannelOverrideMenu(MenuBuilder);
	}

	FOutlinerItemModel::BuildContextMenu(MenuBuilder);
}

void FSectionOutlinerModel::BuildSidebarMenu(FMenuBuilder& MenuBuilder)
{
	const TSharedPtr<FSequencerEditorViewModel> EditorViewModel = GetEditor();
	if (!EditorViewModel.IsValid())
	{
		return;
	}

	const TSharedPtr<FSequencer> Sequencer = EditorViewModel->GetSequencerImpl();
	if (!Sequencer.IsValid())
	{
		return;
	}

	UMovieSceneSection* Section = WeakSection.Get();
	if (!IsValid(Section))
	{
		return;
	}

	TArray<TWeakObjectPtr<>> WeakSections;
	WeakSections.Add(Section);
	SequencerHelpers::BuildEditSectionMenu(Sequencer, WeakSections, MenuBuilder, false);

	if (const TViewModelPtr<FChannelGroupModel> ChannelGroup = TopLevelChannelList.GetHead().ImplicitCast())
	{
		ChannelGroup->BuildChannelOverrideMenu(MenuBuilder);
	}

	FOutlinerItemModel::BuildSidebarMenu(MenuBuilder);
}

void FSectionOutlinerModel::CreateCurveModels(TArray<TUniquePtr<FCurveModel>>& OutCurveModels)
{
	TViewModelPtr<FChannelGroupModel> ChannelGroup = TopLevelChannelList.GetHead().ImplicitCast();
	if (ChannelGroup)
	{
		ChannelGroup->CreateCurveModels(OutCurveModels);
	}
}

/*-----------------------------------------------------------------------------
	IOutlinerExtension
-----------------------------------------------------------------------------*/

FOutlinerSizing FSectionOutlinerModel::GetOutlinerSizing() const
{
	// Get height from the associated section model
	FViewDensityInfo Density = GetEditor()->GetViewDensity();
	const float SectionAreaDefaultHeight = 27.0f;
	float Height = Density.UniformHeight.Get(SectionAreaDefaultHeight);

	if (TSharedPtr<FSectionModel> SectionModel = GetSectionModel())
	{
		if (TSharedPtr<ISequencerSection> SectionInterface = SectionModel->GetSectionInterface())
		{
			Height = SectionInterface->GetSectionHeight(Density);
		}
	}

	return FOutlinerSizing(Height);
}

TSharedPtr<SWidget> FSectionOutlinerModel::CreateOutlinerViewForColumn(const FCreateOutlinerViewParams& InParams, const FName& InColumnName)
{
	using namespace UE::Sequencer;

	TViewModelPtr<FSequencerEditorViewModel> Editor = InParams.Editor->CastThisShared<FSequencerEditorViewModel>();
	if (!Editor)
	{
		return SNullWidget::NullWidget;
	}

	// Label column - display the section's title
	if (InColumnName == FCommonOutlinerNames::Label)
	{
		return SNew(SOutlinerItemViewBase, SharedThis(this), InParams.Editor, InParams.TreeViewRow);
	}

	// KeyFrame column - show add key button if there are keyable channels
	if (InColumnName == FCommonOutlinerNames::KeyFrame)
	{
		if (ViewModelHasKeyableAreas(*this))
		{
			EKeyNavigationButtons Buttons = EKeyNavigationButtons::AddKey;
			return SNew(SSequencerKeyNavigationButtons, SharedThis(this), Editor->GetSequencer())
				.Buttons(Buttons);
		}
	}

	// Nav column - show navigation buttons if there are keys
	if (InColumnName == FCommonOutlinerNames::Nav)
	{
		if (ViewModelHasKeyableAreas(*this))
		{
			EKeyNavigationButtons Buttons = InParams.TreeViewRow->IsColumnVisible(FCommonOutlinerNames::KeyFrame)
				? EKeyNavigationButtons::NavOnly
				: EKeyNavigationButtons::All;

			return SNew(SSequencerKeyNavigationButtons, SharedThis(this), Editor->GetSequencer())
				.Buttons(Buttons);
		}
	}

	return nullptr;
}

FText FSectionOutlinerModel::GetLabel() const
{
	// Try to get the title from the associated FSectionModel's ISequencerSection interface
	if (TSharedPtr<FSectionModel> SectionModel = GetSectionModel())
	{
		if (TSharedPtr<ISequencerSection> SectionInterface = SectionModel->GetSectionInterface())
		{
			FText SectionTitle = SectionInterface->GetSectionTitle();
			if (!SectionTitle.IsEmpty())
			{
				return SectionTitle;
			}
		}
	}

	// Fall back to class display name
	if (UMovieSceneSection* Section = WeakSection.Get())
	{
		return Section->GetClass()->GetDisplayNameText();
	}

	return FText::FromString(TEXT("Section"));
}

FSlateColor FSectionOutlinerModel::GetLabelColor() const
{
	UMovieSceneTrack* Track = GetTrack();
	if (!Track)
	{
		return FSlateColor::UseForeground();
	}

	FMovieSceneLabelParams LabelParams;
	LabelParams.bIsDimmed = IsDimmed();
	if (TViewModelPtr<FSequenceModel> SequenceModel = FindAncestorOfType<FSequenceModel>())
	{
		if (TSharedPtr<FSequencerEditorViewModel> SequencerModel = SequenceModel->GetEditor())
		{
			LabelParams.SequenceID = SequenceModel->GetSequenceID();
			LabelParams.Player = SequencerModel->GetSequencer().Get();
			if (LabelParams.Player)
			{
				if (TViewModelPtr<FObjectBindingModel> ObjectBindingModel = FindAncestorOfType<FObjectBindingModel>())
				{
					LabelParams.BindingID = ObjectBindingModel->GetObjectGuid();

					// If the object binding model has an invalid binding, we want to use its label color, as it may be red or gray depending on situation
					// and we want the children of that to have the same color.
					// Otherwise, we can use the track's label color below
					TArrayView<TWeakObjectPtr<> > BoundObjects = LabelParams.Player->FindBoundObjects(LabelParams.BindingID, LabelParams.SequenceID);
					if (BoundObjects.Num() == 0)
					{
						return ObjectBindingModel->GetLabelColor();
					}
				}
			}
		}
	}

	return Track->GetLabelColor(LabelParams);
}

FSlateFontInfo FSectionOutlinerModel::GetLabelFont() const
{
	bool bAllAnimated = false;
	TViewModelPtr<FChannelGroupModel> TopLevelChannel = TopLevelChannelList.GetHead().ImplicitCast();
	if (TopLevelChannel)
	{
		for (const TViewModelPtr<FChannelModel>& ChannelModel : TopLevelChannel->GetTrackAreaModelListAs<FChannelModel>())
		{
			FMovieSceneChannel* Channel = ChannelModel->GetChannel();
			if (!Channel || Channel->GetNumKeys() == 0)
			{
				return FOutlinerItemModel::GetLabelFont();
			}
			else
			{
				bAllAnimated = true;
			}
		}
		if (bAllAnimated == true)
		{
			return FAppStyle::GetFontStyle("Sequencer.AnimationOutliner.ItalicFont");
		}
	}
	return FOutlinerItemModel::GetLabelFont();
}

const FSlateBrush* FSectionOutlinerModel::GetIconBrush() const
{
	return nullptr;
}

/*-----------------------------------------------------------------------------
	ISectionOwnerExtension
-----------------------------------------------------------------------------*/
FViewModelChildren FSectionOutlinerModel::GetSectionModels()
{
	return GetChildrenForList(&SectionModelList);
}

/*-----------------------------------------------------------------------------
	ITopLevelChannelHolderExtension
-----------------------------------------------------------------------------*/

FViewModelChildren FSectionOutlinerModel::GetTopLevelChannels()
{
	return GetChildrenForList(&TopLevelChannelList);
}

/*-----------------------------------------------------------------------------
	IResizableExtension
-----------------------------------------------------------------------------*/

bool FSectionOutlinerModel::IsResizable() const
{
	UMovieSceneTrack* Track = GetTrack();
	return Track && TrackEditor && TrackEditor->IsResizable(Track);
}

void FSectionOutlinerModel::Resize(float NewSize)
{
	UMovieSceneTrack* Track = GetTrack();

	if (Track && TrackEditor && TrackEditor->IsResizable(Track))
	{
		TrackEditor->Resize(NewSize, Track);
	}
}

/*-----------------------------------------------------------------------------
	ITrackAreaExtension
-----------------------------------------------------------------------------*/

FTrackAreaParameters FSectionOutlinerModel::GetTrackAreaParameters() const
{
	FTrackAreaParameters Params;
	Params.LaneType = ETrackAreaLaneType::Nested;
	Params.TrackLanePadding.Bottom = 1.f;
	return Params;
}

FViewModelVariantIterator FSectionOutlinerModel::GetTrackAreaModelList() const
{
	// Return the section model list so the section appears in the track area for this outliner row
	return &SectionModelList;
}

FViewModelVariantIterator FSectionOutlinerModel::GetTopLevelChildTrackAreaModels() const
{
	// Return the top level channels so they render in the track area beneath this section
	return &TopLevelChannelList;
}

/*-----------------------------------------------------------------------------
	IDimmableExtension
-----------------------------------------------------------------------------*/

bool FSectionOutlinerModel::IsDimmed() const
{
	UMovieSceneTrack* Track = GetTrack();
	UMovieSceneSection* Section = GetSection();

	if (Track && Section)
	{
		if (Track->IsRowEvalDisabled(Section->GetRowIndex()))
		{
			return true;
		}

		if (!Section->IsActive())
		{
			return true;
		}

		FGuid BindingID;
		FMovieSceneSequenceID SequenceID = MovieSceneSequenceID::Root;
		if (TViewModelPtr<FObjectBindingModel> ObjectBindingModel = FindAncestorOfType<FObjectBindingModel>())
		{
			BindingID = ObjectBindingModel->GetObjectGuid();
		}

		if (TViewModelPtr<FSequenceModel> SequenceModel = FindAncestorOfType<FSequenceModel>())
		{
			SequenceID = SequenceModel->GetSequenceID();

			if (TSharedPtr<FSequencerEditorViewModel> SequencerModel = SequenceModel->GetEditor())
			{
				if (Section->ConditionContainer.Condition)
				{
					if (!MovieSceneHelpers::EvaluateSequenceCondition(BindingID, SequenceID, Section->ConditionContainer.Condition, Section, SequencerModel->GetSequencer()->GetSharedPlaybackState()))
					{
						return true;
					}
				}

				if (const FMovieSceneTrackRowMetadata* TrackRowMetadata = Track->FindTrackRowMetadata(Section->GetRowIndex()))
				{
					if (TrackRowMetadata->ConditionContainer.Condition)
					{
						if (!MovieSceneHelpers::EvaluateSequenceCondition(BindingID, SequenceID, TrackRowMetadata->ConditionContainer.Condition, Track, SequencerModel->GetSequencer()->GetSharedPlaybackState()))
						{
							return true;
						}
					}
				}

				if (Track->ConditionContainer.Condition)
				{
					if (!MovieSceneHelpers::EvaluateSequenceCondition(BindingID, SequenceID, Track->ConditionContainer.Condition, Track, SequencerModel->GetSequencer()->GetSharedPlaybackState()))
					{
						return true;
					}
				}
			}
		}
	}

	return FOutlinerItemModel::IsDimmed();
}

/*-----------------------------------------------------------------------------
	IDeletableExtension
-----------------------------------------------------------------------------*/

bool FSectionOutlinerModel::CanDelete(FText* OutErrorMessage) const
{
	if (!WeakSection.IsValid())
	{
		return false;
	}

	// Check if the section interface allows deletion
	if (TSharedPtr<FSectionModel> SectionModel = WeakSectionModel.Pin())
	{
		if (TSharedPtr<ISequencerSection> SectionInterface = SectionModel->GetSectionInterface())
		{
			if (!SectionInterface->IsDeletable())
			{
				return false;
			}
		}
	}

	return true;
}

void FSectionOutlinerModel::Delete()
{
	if (UMovieSceneSection* Section = WeakSection.Get())
	{
		if (UMovieSceneTrack* Track = Section->GetTypedOuter<UMovieSceneTrack>())
		{
			Track->Modify();
			Track->RemoveSection(*Section);
		}
	}
}

/*-----------------------------------------------------------------------------
	ILockableExtension
-----------------------------------------------------------------------------*/

ELockableLockState FSectionOutlinerModel::GetLockState() const
{
	if (UMovieSceneSection* Section = WeakSection.Get())
	{
		return Section->IsLocked() ? ELockableLockState::Locked : ELockableLockState::None;
	}

	return ELockableLockState::None;
}

void FSectionOutlinerModel::SetIsLocked(bool bInIsLocked)
{
	if (UMovieSceneSection* Section = WeakSection.Get())
	{
		Section->SetIsLocked(bInIsLocked);
	}
}

/*-----------------------------------------------------------------------------
	IConditionableExtension
-----------------------------------------------------------------------------*/

const UMovieSceneCondition* FSectionOutlinerModel::GetCondition() const
{
	if (UMovieSceneSection* Section = WeakSection.Get())
	{
		return Section->ConditionContainer.Condition;
	}
	return nullptr;
}

EConditionableConditionState FSectionOutlinerModel::GetConditionState() const
{
	if (UMovieSceneSection* Section = WeakSection.Get())
	{
		TSharedPtr<FSequenceModel> SequenceModel = FindAncestorOfType<FSequenceModel>();
		TSharedPtr<ISequencer> Sequencer = SequenceModel ? SequenceModel->GetSequencer() : nullptr;
		if (Sequencer)
		{
			FGuid BindingID;

			if (TSharedPtr<IObjectBindingExtension> ParentBinding = FindAncestorOfType<IObjectBindingExtension>())
			{
				BindingID = ParentBinding->GetObjectGuid();
			}
			if (Section->ConditionContainer.Condition)
			{
				if (Section->ConditionContainer.Condition->bEditorForceTrue)
				{
					return EConditionableConditionState::HasConditionEditorForceTrue;
				}

				if (MovieSceneHelpers::EvaluateSequenceCondition(BindingID, Sequencer->GetFocusedTemplateID(), Section->ConditionContainer.Condition, Section, Sequencer->GetSharedPlaybackState()))
				{
					return EConditionableConditionState::HasConditionEvaluatingTrue;
				}
				else
				{
					return EConditionableConditionState::HasConditionEvaluatingFalse;
				}
			}
		}
	}
	return EConditionableConditionState::None;
}

void FSectionOutlinerModel::SetConditionEditorForceTrue(bool bEditorForceTrue)
{
	if (UMovieSceneSection* Section = WeakSection.Get())
	{
		if (Section->ConditionContainer.Condition)
		{
			const FScopedTransaction Transaction(NSLOCTEXT("SequencerTrackNode", "ConditionEditorForceTrue", "Set Condition Editor Force True"));
			Section->ConditionContainer.Condition->Modify();
			Section->ConditionContainer.Condition->bEditorForceTrue = bEditorForceTrue;
		}
	}
}

/*-----------------------------------------------------------------------------
	IMutableExtension / ISoloableExtension
-----------------------------------------------------------------------------*/

bool FSectionOutlinerModel::IsMuted() const
{
	if (UMovieSceneSection* Section = WeakSection.Get())
	{
		if (UMovieSceneMuteSoloDecoration* MuteSoloDecoration = Section->FindDecoration<UMovieSceneMuteSoloDecoration>())
		{
			return MuteSoloDecoration->IsMuted();
		}
	}
	return false;
}

void FSectionOutlinerModel::SetIsMuted(bool bIsMuted)
{
	if (UMovieSceneSection* Section = WeakSection.Get())
	{
		const bool bAlwaysMarkDirty = false;
		Section->Modify(bAlwaysMarkDirty);

		if (UMovieSceneMuteSoloDecoration* MuteSoloDecoration = Section->GetOrCreateDecoration<UMovieSceneMuteSoloDecoration>())
		{
			MuteSoloDecoration->SetMuted(bIsMuted);
		}
	}
}

bool FSectionOutlinerModel::IsSolo() const
{
	if (UMovieSceneSection* Section = WeakSection.Get())
	{
		if (UMovieSceneMuteSoloDecoration* MuteSoloDecoration = Section->FindDecoration<UMovieSceneMuteSoloDecoration>())
		{
			return MuteSoloDecoration->IsSoloed();
		}
	}
	return false;
}

void FSectionOutlinerModel::SetIsSoloed(bool bIsSoloed)
{
	if (UMovieSceneSection* Section = WeakSection.Get())
	{
		const bool bAlwaysMarkDirty = false;
		Section->Modify(bAlwaysMarkDirty);

		if (UMovieSceneMuteSoloDecoration* MuteSoloDecoration = Section->GetOrCreateDecoration<UMovieSceneMuteSoloDecoration>())
		{
			MuteSoloDecoration->SetSoloed(bIsSoloed);
		}
	}
}

} // namespace Sequencer
} // namespace UE
