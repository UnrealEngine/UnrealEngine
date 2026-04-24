// Copyright Epic Games, Inc. All Rights Reserved.

#include "SequencerSimpleViewExtension.h"
#include "AnimLayers/SAnimLayerComboBox.h"
#include "ControlRigEditorStyle.h"
#include "ISequencer.h"
#include "LevelSequence.h"
#include "MovieSceneSequence.h"
#include "MVVM/ViewModels/ChannelModel.h"
#include "SequencerToolMenuContext.h"
#include "SimpleView/SequencerSimpleViewExtender.h"
#include "ToolMenu.h"
#include "ToolMenus.h"

#define LOCTEXT_NAMESPACE "SequencerSimpleViewExtension"

namespace UE::ControlRig::SimpleView
{

static const FName SimpleViewControlRigToolbarOwner(TEXT("SimpleViewControlRigToolbar"));

static FDelegateHandle ChannelFilterDelegateHandle;

void FSequencerSimpleViewExtension::Register()
{
	AddSequencerToolbarMenuExtension();
	AddSequencerSimpleViewChannelFilters();
}

void FSequencerSimpleViewExtension::Unregister()
{
	RemoveSequencerToolbarMenuExtension();
	RemoveSequencerSimpleViewChannelFilters();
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
	ChannelFilterDelegateHandle = Sequencer::SimpleView::FSequencerSimpleViewExtender::RegisterChannelFilter(
		[](ISequencer& InSequencer, const Sequencer::FChannelModel& InChannelModel) -> bool
		{
			const UMovieSceneSection* const ChannelSection = InChannelModel.GetSection();
			if (!ChannelSection)
			{
				return false;
			}

			const UAnimLayers* const AnimLayers = UAnimLayers::GetAnimLayers(&InSequencer);
			if (!AnimLayers)
			{
				return true;
			}

			TSet<const UMovieSceneSection*> SelectedLayerSections;
			bool bHasAnySelectedLayer = false;

			for (UAnimLayer* const AnimLayer : AnimLayers->AnimLayers)
			{
				if (!AnimLayer || !AnimLayer->GetSelectedInList())
				{
					continue;
				}

				bHasAnySelectedLayer = true;

				TArray<UMovieSceneSection*> LayerSections;
				AnimLayer->GetSections(LayerSections);

				for (UMovieSceneSection* const Section : LayerSections)
				{
					if (Section)
					{
						SelectedLayerSections.Add(Section);
					}
				}
			}

			// No layer selected in the Anim Layers list => no anim-layer filtering
			if (!bHasAnySelectedLayer)
			{
				return true;
			}

			return SelectedLayerSections.Contains(ChannelSection);
		});
}

void FSequencerSimpleViewExtension::RemoveSequencerSimpleViewChannelFilters()
{
	Sequencer::SimpleView::FSequencerSimpleViewExtender::UnregisterChannelFilter(ChannelFilterDelegateHandle);
}

} // UE::ControlRig::SimpleView

#undef LOCTEXT_NAMESPACE
