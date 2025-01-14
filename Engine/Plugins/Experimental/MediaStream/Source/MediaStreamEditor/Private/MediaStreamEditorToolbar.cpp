// Copyright Epic Games, Inc. All Rights Reserved.

#include "MediaStreamEditorToolbar.h"

#include "Editor.h"
#include "IMediaStreamPlayer.h"
#include "MediaStream.h"
#include "MediaStreamEditorSequencerLibrary.h"
#include "MediaStreamEditorStyle.h"
#include "Misc/Attribute.h"
#include "Textures/SlateIcon.h"
#include "ToolMenu.h"
#include "ToolMenus.h"
#include "ToolMenuSection.h"
#include "UObject/UObjectIterator.h"

#define LOCTEXT_NAMESPACE "MediaStreamEditorToolbar"

namespace UE::MediaStreamEditor::Private
{
	static constexpr const TCHAR* LevelEditorToolbarName = TEXT("LevelEditor.LevelEditorToolBar.User");
	static constexpr const TCHAR* LevelEditorToolbarSectionName = TEXT("MediaStream");
}

FMediaStreamEditorToolbar& FMediaStreamEditorToolbar::Get()
{
	static FMediaStreamEditorToolbar Instance;
	return Instance;
}

void FMediaStreamEditorToolbar::Integrate()
{
	FWorldDelegates::OnWorldCleanup.AddRaw(this, &FMediaStreamEditorToolbar::OnEditorMapCleanup);
	ExtendLevelEditorToolbar();
}

void FMediaStreamEditorToolbar::Disintegrate()
{
	FWorldDelegates::OnWorldCleanup.RemoveAll(this);
	UnextendLevelEditorToolbar();
}

void FMediaStreamEditorToolbar::ExtendLevelEditorToolbar()
{
	using namespace UE::MediaStreamEditor::Private;

	UToolMenus* const ToolMenus = UToolMenus::Get();

	if (!ToolMenus)
	{
		return;
	}

	UToolMenu* const LevelEditorToolbar = ToolMenus->ExtendMenu(LevelEditorToolbarName);

	if (!LevelEditorToolbar)
	{
		return;
	}

	FToolMenuSection& Section = LevelEditorToolbar->FindOrAddSection(LevelEditorToolbarSectionName);

	FToolUIAction Action;
	Action.ExecuteAction.BindRaw(this, &FMediaStreamEditorToolbar::OnToolbarButtonClicked);

	Section.AddEntry(FToolMenuEntry::InitToolBarButton(
		TEXT("ToggleMediaStream"),
		FToolUIActionChoice(Action),
		FText::GetEmpty(),
		LOCTEXT("MediaStreamToolTip", "Open, start and stop all Media Streams."),
		TAttribute<FSlateIcon>::CreateRaw(this, &FMediaStreamEditorToolbar::GetIcon)
	));
}

void FMediaStreamEditorToolbar::UnextendLevelEditorToolbar()
{
	using namespace UE::MediaStreamEditor::Private;

	UToolMenus* const ToolMenus = UToolMenus::Get();

	if (!ToolMenus)
	{
		return;
	}

	UToolMenu* const LevelEditorToolbar = ToolMenus->ExtendMenu(LevelEditorToolbarName);

	if (!LevelEditorToolbar)
	{
		return;
	}

	LevelEditorToolbar->RemoveSection(LevelEditorToolbarSectionName);
}

void FMediaStreamEditorToolbar::OnToolbarButtonClicked(const FToolMenuContext& InContext)
{
	if (!bHasTriggeredLoadAll)
	{
		LoadAllSources();
		return;
	}

	switch (EditorPlaybackState)
	{
		case EMediaStreamPlaybackState::Pause:
			EditorPlaybackState = EMediaStreamPlaybackState::Play;
			break;

		case EMediaStreamPlaybackState::Play:
			EditorPlaybackState = EMediaStreamPlaybackState::Pause;
			break;

		default:
			return;
	}

	for (UMediaStream* MediaStream : TObjectRange<UMediaStream>())
	{
		if (!FMediaStreamEditorSequencerLibrary::HasTrack(MediaStream))
		{
			if (IMediaStreamPlayer* MediaStreamPlayer = MediaStream->GetPlayer().GetInterface())
			{
				switch (EditorPlaybackState)
				{
					case EMediaStreamPlaybackState::Pause:
						MediaStreamPlayer->Pause();
						break;

					case EMediaStreamPlaybackState::Play:
						MediaStreamPlayer->Play();
						break;

					default:
						break;
				}
			}
		}
	}
}

FSlateIcon FMediaStreamEditorToolbar::GetIcon() const
{
	static const FSlateIcon OpenButton = FSlateIcon(FMediaStreamEditorStyle::Get()->GetStyleSetName(), TEXT("MediaStreamEditor.OpenMedia"));
	static const FSlateIcon PlayButton = FSlateIcon(FMediaStreamEditorStyle::Get()->GetStyleSetName(), TEXT("MediaStreamEditor.PlayMedia"));
	static const FSlateIcon PauseButton = FSlateIcon(FMediaStreamEditorStyle::Get()->GetStyleSetName(), TEXT("MediaStreamEditor.PauseMedia"));

	if (!bHasTriggeredLoadAll)
	{
		return OpenButton;
	}

	switch (EditorPlaybackState)
	{
		case EMediaStreamPlaybackState::Pause:
			return PlayButton;

		case EMediaStreamPlaybackState::Play:
			return PauseButton;

		default:
			return FSlateIcon();
	}
}

void FMediaStreamEditorToolbar::LoadAllSources()
{
	bHasTriggeredLoadAll = true;

	for (UMediaStream* MediaStream : TObjectRange<UMediaStream>())
	{
		if (IMediaStreamPlayer* MediaStreamPlayer = MediaStream->GetPlayer().GetInterface())
		{
			MediaStreamPlayer->OpenSource();
		}
	}
}

void FMediaStreamEditorToolbar::OnEditorMapCleanup(UWorld* InWorld, bool bInSessionEnded, bool bInCleanupResources)
{
	bHasTriggeredLoadAll = false;
}

#undef LOCTEXT_NAMESPACE
