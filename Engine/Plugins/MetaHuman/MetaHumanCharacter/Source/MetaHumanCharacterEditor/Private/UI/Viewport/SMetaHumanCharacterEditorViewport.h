// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "SAssetEditorViewport.h"
#include "MetaHumanCharacterViewport.h"

class SMetaHumanCharacterEditorViewport : public SAssetEditorViewport
{
public:
	virtual TSharedPtr<SWidget> BuildViewportToolbar() override;

	TSharedPtr<class SComboButton> CustomEnvironmentSelectionBox;

	TSharedRef<class FMetaHumanCharacterViewportClient> GetMetaHumanCharacterEditorViewportClient() const;

protected:

	virtual void BindCommands() override;

private:

	void FocusOnFrame(EMetaHumanCharacterCameraFrame FrameToFocus);

	bool IsCameraFrameChecked(EMetaHumanCharacterCameraFrame Frame) const;
};