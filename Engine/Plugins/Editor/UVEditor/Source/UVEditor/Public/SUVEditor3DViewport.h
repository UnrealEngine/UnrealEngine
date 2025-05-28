// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"

#include "SAssetEditorViewport.h"

/**
 * Viewport used for live preview in UV editor. Has a custom toolbar overlay at the top.
 */
class UVEDITOR_API SUVEditor3DViewport : public SAssetEditorViewport 
{
public:

	// SAssetEditorViewport
	virtual void BindCommands() override;
	virtual TSharedPtr<SWidget> BuildViewportToolbar() override;

};
