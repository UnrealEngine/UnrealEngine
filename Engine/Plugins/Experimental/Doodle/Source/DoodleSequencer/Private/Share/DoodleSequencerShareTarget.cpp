// Copyright Epic Games, Inc. All Rights Reserved.

#include "DoodleSequencerShareTarget.h"
#include "DoodleScene.h"
#include "DoodleSequencerFunctions.h"
#include "DoodleSequencerModule.h"
#include "EditorViewportClient.h"
#include "ISequencer.h"
#include "MovieSceneDoodleBinding.h"
#include "SEditorViewport.h"
#include "Share/DoodleEditorShareRequest.h"
#include "Styling/AppStyle.h"
#include "Viewport/DoodleEditorViewportFunctions.h"

#define LOCTEXT_NAMESPACE "DoodleSequencerShareTarget"

namespace UE::Doodle
{

FShareTargetMetadata FShareTargetSequencer::GetMetadata() const
{
	return
		{
			.Name        = "Sequencer",
			.DisplayName = LOCTEXT("SequencerDisplayName", "Add to Level Sequence"),
			.ToolTip     = LOCTEXT("SequencerTooltip", "Adds the drawing to the currently opened sequence"),
			.Icon        = FSlateIcon(FAppStyle::GetAppStyleSetName(), "LevelEditor.Tabs.Cinematics"),
			.Category    = EShareTargetCategory::Apps,
		};
}

bool FShareTargetSequencer::IsCompatible(const FShareRequest& InRequest) const
{
	if (!FSequencerModule::FindActiveLevelSequencer().IsValid())
	{
		return false;
	}

	// Sequencer share target only compatible in level editor
	if (TSharedPtr<const SEditorViewport> Viewport = FindEditorViewport(InRequest))
	{
		const TSharedPtr<FEditorViewportClient> ViewportClient = Viewport->GetViewportClient();
		return ViewportClient.IsValid() && ViewportClient->IsLevelEditorClient();
	}

	return false;
}

bool FShareTargetSequencer::Share(const FShareRequest& InRequest)
{
	const TSharedPtr<ISequencer> Sequencer = FSequencerModule::FindActiveLevelSequencer();
	if (!Sequencer.IsValid())
	{
		return false;
	}

	FDoodleScene Scene;
	{
		const TSharedPtr<SEditorViewport> Viewport = FindEditorViewport(InRequest);
		if (!Viewport.IsValid())
		{
			return false;
		}

		const FDoodleScene* const ViewportScene = FindViewportScratchScene(Viewport);
		if (!ViewportScene)
		{
			return false;
		}

		Scene = *ViewportScene;
	}

	UMovieSceneDoodleBinding* Binding = nullptr;
	if (!CreateDoodleBinding(Sequencer, /*Out*/&Binding))
	{
		return false;
	}
	check(Binding);

	Binding->SetDoodleScene(MoveTemp(Scene));

	// Empty selection. FSequencer::OnAddTrack already empties selection, but we don't want to select this new binding automatically.
	Sequencer->EmptySelection();
	return true;
}

} // UE::Doodle

#undef LOCTEXT_NAMESPACE
