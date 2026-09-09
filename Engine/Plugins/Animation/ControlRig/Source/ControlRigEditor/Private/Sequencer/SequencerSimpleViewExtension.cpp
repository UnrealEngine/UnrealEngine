// Copyright Epic Games, Inc. All Rights Reserved.

#include "SequencerSimpleViewExtension.h"
#include "AnimDetails/AnimDetailsProxyManager.h"
#include "AnimDetails/AnimDetailsSelection.h"
#include "AnimDetails/AnimDetailsSettings.h"
#include "AnimDetails/Widgets/SAnimDetailsOptions.h"
#include "AnimLayers/AnimLayers.h"
#include "AnimLayers/SAnimLayerComboBox.h"
#include "ControlRigEditorStyle.h"
#include "EditMode/ControlRigEditMode.h"
#include "EditorModeManager.h"
#include "ISequencer.h"
#include "LevelSequence.h"
#include "MovieSceneSequence.h"
#include "MovieSceneTrack.h"
#include "MVVM/ViewModels/ChannelModel.h"
#include "MVVM/ViewModels/SequencerEditorViewModel.h"
#include "MVVM/ViewModels/ViewModelIterators.h"
#include "Sections/MovieScene3DTransformSection.h"
#include "Sequencer/MovieSceneControlRigParameterSection.h"
#include "Sequencer/MovieSceneControlRigParameterTrack.h"
#include "SequencerToolMenuContext.h"
#include "SimpleView/SequencerSimpleViewExtender.h"
#include "ToolMenu.h"
#include "ToolMenus.h"

#define LOCTEXT_NAMESPACE "SequencerSimpleViewExtension"

namespace UE::ControlRig::SimpleView
{

static const FName SimpleViewControlRigToolbarOwner(TEXT("SimpleViewControlRigToolbar"));

static FDelegateHandle ChannelFilterDelegateHandle;
static FDelegateHandle AnimDetailsChannelFilterDelegateHandle;
static FDelegateHandle AnimDetailsSelectionChangedDelegateHandle;
static FDelegateHandle AnimDetailsSettingChangedDelegateHandle;
static FDelegateHandle AdditionalSelectedModelsDelegateHandle;

/** @return true when any anim layer claims the section */
static bool IsSectionInAnimLayers(const UAnimLayers& InAnimLayers, const UMovieSceneSection& InSection)
{
	for (const UAnimLayer* const AnimLayer : InAnimLayers.AnimLayers)
	{
		if (!AnimLayer)
		{
			continue;
		}

		if (AnimLayer->HasSection(InSection))
		{
			return true;
		}
	}

	return false;
}

/**
 * Routes a Control Rig channel to the section its control keys into. Channels the section owns rather than a
 * control, such as the Weight or a constraint, have no control name to look up and nothing routes them, so
 * their keys always land on their own section.
 */
static UMovieSceneSection* ResolveControlRigSectionToKey(UMovieSceneControlRigParameterSection& InControlRigSection
	, const FMovieSceneChannel* const InChannel)
{
	const UMovieSceneControlRigParameterTrack* const ControlRigTrack = InControlRigSection.GetTypedOuter<UMovieSceneControlRigParameterTrack>();
	if (!ControlRigTrack)
	{
		return &InControlRigSection;
	}

	const MovieScene::FControlRigChannelMetaData ChannelMetaData = InControlRigSection.GetChannelMetaData(InChannel);
	if (!ChannelMetaData)
	{
		return &InControlRigSection;
	}

	if (UMovieSceneSection* const SectionToKey = ControlRigTrack->GetSectionToKey(ChannelMetaData.GetControlName()))
	{
		return SectionToKey;
	}

	return &InControlRigSection;
}

UMovieSceneSection* ResolveSectionToKey(UMovieSceneSection& InChannelSection, const FMovieSceneChannel* const InChannel)
{
	if (UMovieSceneControlRigParameterSection* const ControlRigSection = Cast<UMovieSceneControlRigParameterSection>(&InChannelSection))
	{
		return ResolveControlRigSectionToKey(*ControlRigSection, InChannel);
	}

	const UMovieSceneTrack* const Track = InChannelSection.GetTypedOuter<UMovieSceneTrack>();
	if (!Track)
	{
		return &InChannelSection;
	}

	if (UMovieSceneSection* const SectionToKey = Track->GetSectionToKey())
	{
		return SectionToKey;
	}

	return &InChannelSection;
}

bool IsSectionOwnedChannel(UMovieSceneSection& InChannelSection, const FMovieSceneChannel* const InChannel)
{
	if (UMovieScene3DTransformSection* const TransformSection = Cast<UMovieScene3DTransformSection>(&InChannelSection))
	{
		return InChannel == TransformSection->GetWeightChannel();
	}

	const UMovieSceneControlRigParameterSection* const ControlRigSection =
		Cast<UMovieSceneControlRigParameterSection>(&InChannelSection);
	if (!ControlRigSection)
	{
		return false;
	}

	return !ControlRigSection->GetChannelMetaData(InChannel);
}

/** @return true when the channel's keys land on its own section, or when no anim layer claims that section */
static bool ShouldChannelPassSectionToKeyFilter(const UAnimLayers& InAnimLayers, const Sequencer::FChannelModel& InChannelModel)
{
	UMovieSceneSection* const ChannelSection = InChannelModel.GetSection();
	if (!ChannelSection)
	{
		return false;
	}

	const FMovieSceneChannel* const Channel = InChannelModel.GetChannel();

	// A channel the section owns keys onto its own section, whatever the track routes for its properties
	if (IsSectionOwnedChannel(*ChannelSection, Channel))
	{
		return true;
	}

	if (ResolveSectionToKey(*ChannelSection, Channel) == ChannelSection)
	{
		return true;
	}

	// A section no anim layer claims is left alone, whatever its blend type. That covers multi section
	// tracks outside the anim layer system, whose extra sections would otherwise be hidden.
	return !IsSectionInAnimLayers(InAnimLayers, *ChannelSection);
}

void FSequencerSimpleViewExtension::Register()
{
	AddSequencerToolbarMenuExtension();
	AddSequencerSimpleViewChannelFilters();
	AddAdditionalSelectedViewModels();
}

void FSequencerSimpleViewExtension::Unregister()
{
	RemoveSequencerToolbarMenuExtension();
	RemoveSequencerSimpleViewChannelFilters();
	RemoveAdditionalSelectedViewModels();
}

void FSequencerSimpleViewExtension::AddSequencerToolbarMenuExtension()
{
	if (!FModuleManager::Get().IsModuleLoaded(TEXT("ToolMenus")))
	{
		return;
	}

	UToolMenus* const ToolMenus = UToolMenus::Get();
	if (!ToolMenus)
	{
		return;
	}

	FToolMenuOwnerScoped OwnerScoped(SimpleViewControlRigToolbarOwner);

	UToolMenu* const ExtendedMenu = ToolMenus->ExtendMenu(TEXT("Sequencer.MainToolBar"));
	if (!ExtendedMenu)
	{
		return;
	}

	FToolMenuSection& Section = ExtendedMenu->FindOrAddSection(TEXT("SimpleView")
		, LOCTEXT("SimpleViewSection", "Simple View")
		, FToolMenuInsert(NAME_None, EToolMenuInsertType::Last));

	FToolMenuEntry& AnimLayersEntry = Section.AddDynamicEntry(TEXT("AnimLayers"), FNewToolMenuSectionDelegate::CreateStatic(&AddAnimLayersComboBox));
	AnimLayersEntry.WidgetData.StyleParams.VerticalAlignment = VAlign_Center;
	AnimLayersEntry.WidgetData.bNoPadding = true;
}

void FSequencerSimpleViewExtension::RemoveSequencerToolbarMenuExtension()
{
	if (!FModuleManager::Get().IsModuleLoaded(TEXT("ToolMenus")))
	{
		return;
	}

	UToolMenus* const ToolMenus = UToolMenus::Get();
	if (!ToolMenus)
	{
		return;
	}

	ToolMenus->UnregisterOwnerByName(SimpleViewControlRigToolbarOwner);
}

void FSequencerSimpleViewExtension::AddAnimLayersComboBox(FToolMenuSection& InSection)
{
	const USequencerToolMenuContext* const Context = InSection.FindContext<USequencerToolMenuContext>();
	if (!Context)
	{
		return;
	}

	const TSharedPtr<ISequencer> Sequencer = Context->WeakSequencer.Pin();
	if (!Sequencer.IsValid())
	{
		return;
	}

	const TWeakPtr<ISequencer> WeakSequencer = Context->WeakSequencer;

	if (!SupportsAnimLayerComboBox(WeakSequencer))
	{
		return;
	}

	const TSharedRef<SAnimLayerComboBox> AnimLayersComboBox = SNew(SAnimLayerComboBox, WeakSequencer)
		.Visibility(TAttribute<EVisibility>::CreateStatic(&GetAnimLayerComboBoxVisibility, WeakSequencer));

	const FText AnimLayersLabel = LOCTEXT("AnimLayersLabel", "Anim Layers");
	FToolMenuEntry AnimLayersEntry = FToolMenuEntry::InitWidget(TEXT("AnimLayerComboBox")
		, AnimLayersComboBox, AnimLayersLabel);
	AnimLayersEntry.StyleNameOverride = TEXT("SequencerToolbar");
	AnimLayersEntry.ToolTip = AnimLayersLabel;
	AnimLayersEntry.Icon = FSlateIcon(FControlRigEditorStyle::Get().GetStyleSetName(), TEXT("ControlRig.AnimLayers"));
	AnimLayersEntry.Visibility = TAttribute<EVisibility>::CreateStatic(&GetAnimLayerComboBoxVisibility, WeakSequencer);
	AnimLayersEntry.WidgetData.StyleParams.VerticalAlignment = VAlign_Center;
	AnimLayersEntry.WidgetData.bNoPadding = true;
	InSection.AddEntry(AnimLayersEntry);
}

bool FSequencerSimpleViewExtension::SupportsAnimLayerComboBox(const TWeakPtr<ISequencer> InWeakSequencer)
{
	const TSharedPtr<ISequencer> Sequencer = InWeakSequencer.Pin();
	if (!Sequencer.IsValid())
	{
		return false;
	}

	const UMovieSceneSequence* const RootSequence = Sequencer->GetRootMovieSceneSequence();
	return RootSequence && RootSequence->IsA<ULevelSequence>();
}

EVisibility FSequencerSimpleViewExtension::GetAnimLayerComboBoxVisibility(const TWeakPtr<ISequencer> InWeakSequencer)
{
	if (!SupportsAnimLayerComboBox(InWeakSequencer))
	{
		return EVisibility::Collapsed;
	}

	const auto Sequencer = InWeakSequencer.Pin();
	if (!Sequencer.IsValid())
	{
		return EVisibility::Collapsed;
	}

	return Sequencer->IsSimpleView() ? EVisibility::Visible : EVisibility::Collapsed;
}

void FSequencerSimpleViewExtension::AddSequencerSimpleViewChannelFilters()
{
	using namespace Sequencer::SimpleView;

	ChannelFilterDelegateHandle = FSequencerSimpleViewExtender::RegisterChannelFilter(&IsChannelVisibleForAnimLayers);
	AnimDetailsChannelFilterDelegateHandle = FSequencerSimpleViewExtender::RegisterChannelFilter(&IsChannelVisibleForAnimDetails);

	// The anim details channel filter depends on the anim details selection and its own setting, so let the simple view timeline recache its channels when either changes
	AnimDetailsSelectionChangedDelegateHandle = UAnimDetailsSelection::OnChanged().AddStatic(&OnAnimDetailsSelectionChanged);
	AnimDetailsSettingChangedDelegateHandle = ControlRigEditor::SAnimDetailsOptions::OnChanged().AddStatic(&OnAnimDetailsOptionChanged);
}

void FSequencerSimpleViewExtension::RemoveSequencerSimpleViewChannelFilters()
{
	using namespace Sequencer::SimpleView;

	FSequencerSimpleViewExtender::UnregisterChannelFilter(ChannelFilterDelegateHandle);
	FSequencerSimpleViewExtender::UnregisterChannelFilter(AnimDetailsChannelFilterDelegateHandle);

	UAnimDetailsSelection::OnChanged().Remove(AnimDetailsSelectionChangedDelegateHandle);
	ControlRigEditor::SAnimDetailsOptions::OnChanged().Remove(AnimDetailsSettingChangedDelegateHandle);
}

bool FSequencerSimpleViewExtension::IsChannelVisibleForAnimLayers(ISequencer& InSequencer, const Sequencer::FChannelModel& InChannelModel)
{
	const UAnimLayers* const AnimLayers = UAnimLayers::GetAnimLayers(&InSequencer);
	return AnimLayers ? ShouldChannelPassSectionToKeyFilter(*AnimLayers, InChannelModel) : true;
}

bool FSequencerSimpleViewExtension::IsChannelVisibleForAnimDetails(ISequencer& InSequencer, const Sequencer::FChannelModel& InChannelModel)
{
	if (!GetDefault<UAnimDetailsSettings>()->bSyncTimelineDisplay)
	{
		return true;
	}

	const FControlRigEditMode* const EditMode = static_cast<FControlRigEditMode*>(GLevelEditorModeTools().GetActiveMode(FControlRigEditMode::ModeName));
	const UAnimDetailsProxyManager* const ProxyManager = EditMode ? EditMode->GetAnimDetailsProxyManager() : nullptr;
	if (!ProxyManager)
	{
		return true;
	}

	// Anim details only reflects the sequencer its proxy manager is assigned to
	if (ProxyManager->GetSequencer().Get() != &InSequencer)
	{
		return true;
	}

	// Without a selection there is nothing to sync the timeline to
	const UAnimDetailsSelection* const AnimDetailsSelection = ProxyManager->GetAnimDetailsSelection();
	if (!AnimDetailsSelection || AnimDetailsSelection->GetNumSelectedProperties() == 0)
	{
		return true;
	}

	return AnimDetailsSelection->IsChannelSelected(InChannelModel.GetSection(), InChannelModel.GetChannelName());
}

void FSequencerSimpleViewExtension::OnAnimDetailsSelectionChanged()
{
	if (GetDefault<UAnimDetailsSettings>()->bSyncTimelineDisplay)
	{
		Sequencer::SimpleView::FSequencerSimpleViewExtender::OnChannelFiltersChanged().Broadcast();
	}
}

void FSequencerSimpleViewExtension::OnAnimDetailsOptionChanged(const FName InPropertyName)
{
	// Recache both when the setting is turned on and off
	if (InPropertyName == GET_MEMBER_NAME_CHECKED(UAnimDetailsSettings, bSyncTimelineDisplay))
	{
		Sequencer::SimpleView::FSequencerSimpleViewExtender::OnChannelFiltersChanged().Broadcast();
	}
}

static void EnumerateChannelModelsForCurrentControlSelection(const ISequencer& InSequencer
	, TFunctionRef<bool(const Sequencer::FViewModelPtr&)> InCallback)
{
	using namespace UE::Sequencer;

	const TSharedPtr<FSequencerEditorViewModel> ViewModel = InSequencer.GetViewModel();
	if (!ViewModel.IsValid())
	{
		return;
	}

	const TViewModelPtr<FViewModel> RootModel = ViewModel->GetRootModel();
	if (!RootModel.IsValid())
	{
		return;
	}

	TMap<const UControlRig*, TSet<FName>> SelectedControlsByRig;

	for (const TViewModelPtr<FChannelModel>& ChannelModel : RootModel->GetDescendantsOfType<FChannelModel>())
	{
		if (!ChannelModel.IsValid() || !ChannelModel->GetKeyArea().IsValid())
		{
			continue;
		}

		const UMovieSceneControlRigParameterSection* const ControlRigSection = Cast<UMovieSceneControlRigParameterSection>(ChannelModel->GetSection());
		if (!ControlRigSection)
		{
			continue;
		}

		const UControlRig* const ControlRig = ControlRigSection->GetControlRig();
		if (!ControlRig)
		{
			continue;
		}

		const TSet<FName>* SelectedControls = SelectedControlsByRig.Find(ControlRig);
		if (!SelectedControls)
		{
			TSet<FName> ControlNames;

			for (const FName ControlName : ControlRig->CurrentControlSelection())
			{
				ControlNames.Add(ControlName);
			}

			SelectedControls = &SelectedControlsByRig.Add(ControlRig, MoveTemp(ControlNames));
		}

		if (SelectedControls->IsEmpty())
		{
			continue;
		}

		const MovieScene::FControlRigChannelMetaData ChannelMetaData = ControlRigSection->GetChannelMetaData(ChannelModel->GetChannel());
		if (!ChannelMetaData || !SelectedControls->Contains(ChannelMetaData.GetControlName()))
		{
			continue;
		}

		if (!InCallback(ChannelModel))
		{
			return;
		}
	}
}

void FSequencerSimpleViewExtension::AddAdditionalSelectedViewModels()
{
	AdditionalSelectedModelsDelegateHandle = Sequencer::SimpleView::FSequencerSimpleViewExtender::RegisterAdditionalSelectedModels(
		FOnEnumerateAdditionalSimpleViewSelectedModels::FDelegate::CreateLambda(
		[](const ISequencer& InSequencer, TFunctionRef<bool(const Sequencer::FViewModelPtr&)> InCallback)
		{
			// Also keep channels for viewport-selected rig controls visible even if actor selection sync replaces the outliner selection.
			EnumerateChannelModelsForCurrentControlSelection(InSequencer, InCallback);
		}));
}

void FSequencerSimpleViewExtension::RemoveAdditionalSelectedViewModels()
{
	Sequencer::SimpleView::FSequencerSimpleViewExtender::UnregisterAdditionalSelectedModels(AdditionalSelectedModelsDelegateHandle);
}

} // UE::ControlRig::SimpleView

#undef LOCTEXT_NAMESPACE
