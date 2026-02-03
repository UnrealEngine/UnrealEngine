// Copyright Epic Games, Inc. All Rights Reserved.

#include "TransportControlsHelper.h"
#include "Framework/Docking/TabManager.h"
#include "ISequencer.h"
#include "LevelSequence.h"
#include "SequencerSettings.h"
#include "SPopoutTabInlineContent.h"
#include "ToolMenus.h"
#include "Widgets/Layout/SScaleBox.h"
#include "WorkspaceMenuStructure.h"
#include "WorkspaceMenuStructureModule.h"

#define LOCTEXT_NAMESPACE "TransportControlsHelper"

namespace UE::Sequencer
{

TSharedRef<SPopoutTabInlineContent> MakePopoutTransportControls(const TSharedRef<ISequencer>& InSequencer
	, const TSharedPtr<FTabManager>& InTabManager, const TSharedPtr<SWidget>& InOverriddenContent)
{
	const USequencerSettings* const SequencerSettings = InSequencer->GetSequencerSettings();
	check(SequencerSettings);

	const FName TabId = FName(*FString::Printf(TEXT("Sequencer.TransportControls.%s"), *SequencerSettings->GetName()));
	const TWeakPtr<ISequencer> WeakSequencer = InSequencer;
	const TSharedPtr<SWidget> Content = InOverriddenContent.IsValid()
		? InOverriddenContent : InSequencer->MakeTransportControls(true);

	return SNew(SPopoutTabInlineContent)
		.TabManager(InTabManager)
		.TabRole(ETabRole::PanelTab)
		.TabId(TabId)
		.TabDisplayName(LOCTEXT("TransportControlsTabName", "Transport"))
		.TabIcon(FSlateIcon(FAppStyle::GetAppStyleSetName(), TEXT("Sequencer.Transport.Looping")))
		.TabGroup(WorkspaceMenu::GetMenuStructure().GetLevelEditorCinematicsCategory())
		.AutosizeWhenFloating(true)
		.HideDockTabStackTab(true)
		.InitiallyPoppedOut(SequencerSettings->AreTransportControlsPoppedOut())
		.OnPopoutStateChanged_Lambda([WeakSequencer](const bool bPoppedOut)
			{
				const TSharedPtr<ISequencer> Sequencer = WeakSequencer.Pin();
				USequencerSettings* const SequencerSettings = Sequencer.IsValid()
					? Sequencer->GetSequencerSettings() : nullptr;
				if (SequencerSettings)
				{
					SequencerSettings->SetTransportControlsPoppedOut(bPoppedOut);
				}
			})
		[
			Content.ToSharedRef()
		];
}

}

#undef LOCTEXT_NAMESPACE
