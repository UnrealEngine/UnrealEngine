// Copyright Epic Games, Inc. All Rights Reserved.

#include "MediaStreamEditorToolbar.h"

#include "MediaStreamEditorStyle.h"
#include "MediaStreamModule.h"
#include "Misc/Attribute.h"
#include "Textures/SlateIcon.h"
#include "ToolMenu.h"
#include "ToolMenus.h"
#include "ToolMenuSection.h"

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
	ExtendLevelEditorToolbar();
}

void FMediaStreamEditorToolbar::Disintegrate()
{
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
		LOCTEXT("MediaStreamToolTip", "Start or stop all Media Streams."),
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

	FMediaStreamModule::Get().GetEditorPlaybackStateEvent().Broadcast(EditorPlaybackState);
}

FSlateIcon FMediaStreamEditorToolbar::GetIcon() const
{
	static const FSlateIcon PlayButton = FSlateIcon(FMediaStreamEditorStyle::Get()->GetStyleSetName(), TEXT("MediaStreamEditor.PlayMedia"));
	static const FSlateIcon PauseButton = FSlateIcon(FMediaStreamEditorStyle::Get()->GetStyleSetName(), TEXT("MediaStreamEditor.PauseMedia"));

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

#undef LOCTEXT_NAMESPACE
