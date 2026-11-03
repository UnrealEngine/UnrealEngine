// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"
#include "IDetailCustomization.h"
#include "Input/Reply.h"
#include "Templates/SharedPointer.h"
#include "UnrealCanvasVersionManager.h"
#include "Widgets/Input/SComboBox.h"

class IPropertyHandle;

// Customizes the UUnrealCanvasBridgeSettings details panel in Editor Preferences >
// Plugins > Unreal Canvas Bridge with a Version Selection category (pinned-version
// dropdown, build server status, refresh button).
class FUnrealCanvasBridgeSettingsCustomization : public IDetailCustomization
{
public:
	static TSharedRef<IDetailCustomization> MakeInstance();

	FUnrealCanvasBridgeSettingsCustomization();
	virtual ~FUnrealCanvasBridgeSettingsCustomization() override;

	virtual void CustomizeDetails(IDetailLayoutBuilder& DetailBuilder) override;

private:
	void OnVersionPickedFromSettings(TSharedPtr<FUnrealCanvasVersionInfo> NewVersion);
	FReply HandleRefreshVersionsClicked();

	/** Repopulate the pinned-version dropdown from the module's current version list. */
	void RebuildVersionOptions();

	TSharedPtr<IPropertyHandle> PinHandle;
	TSharedPtr<IPropertyHandle> ModeHandle;
	TSharedPtr<IPropertyHandle> ShowPreviewHandle;
	TArray<TSharedPtr<FUnrealCanvasVersionInfo>> VersionOptions;
	TSharedPtr<SComboBox<TSharedPtr<FUnrealCanvasVersionInfo>>> VersionCombo;

	/** "(use project default)" + discovered Config/<SharedFolderName>/ folder names. */
	TArray<TSharedPtr<FString>> OverrideOptions;
	TSharedPtr<SComboBox<TSharedPtr<FString>>> OverrideCombo;
	TSharedPtr<IPropertyHandle> OverrideHandle;

	FDelegateHandle OnRemoteVersionsChangedHandle;
};
