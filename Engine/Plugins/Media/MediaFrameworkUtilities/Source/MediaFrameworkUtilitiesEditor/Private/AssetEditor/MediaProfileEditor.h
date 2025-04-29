// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"
#include "Toolkits/AssetEditorToolkit.h"

class UMediaProfile;

/**
 * Media profile editor 2.0, which replaces the old, simple editor with a more robust one
 */
class FMediaProfileEditor : public FAssetEditorToolkit
{
private:
	static const FName AppName;
	static const FName MediaOutputTabId;
	static const FName MediaTreeTabId;
	static const FName DetailsTabId;
	static const FName TimecodeTabId;
	
public:
	static TSharedRef<FMediaProfileEditor> CreateMediaProfileEditor(const EToolkitMode::Type Mode, const TSharedPtr< IToolkitHost >& InitToolkitHost, UMediaProfile* InMediaProfile);

	void Initialize(const EToolkitMode::Type Mode, const TSharedPtr< IToolkitHost >& InitToolkitHost, UMediaProfile* InMediaProfile);

	// IToolkit interface
	virtual void RegisterTabSpawners(const TSharedRef<class FTabManager>& InTabManager) override;
	virtual void UnregisterTabSpawners(const TSharedRef<class FTabManager>& InTabManager) override;
	// End of IToolkit interface

	// FAssetEditorToolkit
	virtual FName GetToolkitFName() const override;
	virtual FText GetBaseToolkitName() const override;
	virtual FText GetToolkitName() const override;
	virtual FText GetToolkitToolTipText() const override;
	virtual FString GetWorldCentricTabPrefix() const override;
	virtual FLinearColor GetWorldCentricTabColorScale() const override;
	// End of FAssetEditorToolkit

private:
	TSharedRef<SDockTab> SpawnTab_MediaOutput(const FSpawnTabArgs& InArgs);
	TSharedRef<SDockTab> SpawnTab_MediaTree(const FSpawnTabArgs& InArgs);
	TSharedRef<SDockTab> SpawnTab_Details(const FSpawnTabArgs& InArgs);
	TSharedRef<SDockTab> SpawnTab_Timecode(const FSpawnTabArgs& InArgs);
private:
	/** The media profile being edited by this editor */
	TObjectPtr<UMediaProfile> MediaProfileBeingEdited;

	/** Details view to display the media profile properties */
	TSharedPtr<IDetailsView> DetailsView;
};
