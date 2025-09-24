// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "PVEditorSettings.h"
#include "Widgets/AssetEditorViewport/SPCGEditorViewport.h"

struct FToolMenuEntry;
class UPVEditorSettings;

class SPVEditorViewport : public SPCGEditorViewport
{
public:
	FToolMenuEntry CreateSettingsToolbarMenu();

protected:
	virtual TSharedPtr<SWidget> BuildViewportToolbar() override;
	virtual void BindCommands() override;

private:
	void ToggleShowManniquen();
	bool IsShowManniquenChecked() const;
	void SetMannequinState(bool InEnable);

protected:
	virtual void OnSetupScene() override;
	virtual void OnResetScene() override;
};
