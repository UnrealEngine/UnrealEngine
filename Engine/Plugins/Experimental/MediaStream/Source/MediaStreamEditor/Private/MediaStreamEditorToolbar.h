// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "MediaStreamEnums.h"

struct FToolMenuContext;
struct FSlateIcon;

/** Responsible for manipulating the Level Editor toolbar for the Motion Design Editor */
class FMediaStreamEditorToolbar
{
public:
	static FMediaStreamEditorToolbar& Get();

	void Integrate();

	void Disintegrate();

private:
	EMediaStreamPlaybackState EditorPlaybackState = EMediaStreamPlaybackState::Pause;

	void ExtendLevelEditorToolbar();

	void UnextendLevelEditorToolbar();

	void OnToolbarButtonClicked(const FToolMenuContext& InContext);

	FSlateIcon GetIcon() const;
};
