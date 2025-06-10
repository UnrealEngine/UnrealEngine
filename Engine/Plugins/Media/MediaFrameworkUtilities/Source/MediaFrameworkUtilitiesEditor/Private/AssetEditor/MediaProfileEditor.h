// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"
#include "Toolkits/AssetEditorToolkit.h"

class FMediaFrameworkCaptureLevelEditorViewportClient;
class UMediaFrameworkWorldSettingsAssetUserData;
class UMediaOutput;
class UMediaCapture;
class UMediaProfile;
class SMediaProfileDetailsPanel;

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

	virtual ~FMediaProfileEditor() override;
	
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

	/** Determines if the specified media output is currently capturing */
	bool IsMediaOutputCapturing(UMediaOutput* InMediaOutput) const;

	/** Determines if the specified media output is properly configured for capturing */
	bool CanMediaOutputCapture(UMediaOutput* InMediaOutput) const;
	
	/** Starts capturing the specified media output */
	void StartCapturingMediaOutput(UMediaOutput* InMediaOutput);

	/** Stops capture on any live captures for the specified media output */
	void StopCapturingMediaOutput(UMediaOutput* InMediaOutput);

	/** Stops capture on all live captures */
	void StopCapturingAllMediaOutputs();
	
	/** Gets a valid media capture settings object if one is found, or attempts to add one to the world if one is not found */
	static UMediaFrameworkWorldSettingsAssetUserData* FindOrAddMediaFrameworkCaptureSettings();

	/** Gets the delegate that is raised when the capture settings object has been changed for any reason */
	FSimpleMulticastDelegate& GetOnCaptureSettingsObjectChanged() { return OnCaptureSettingsObjectChanged; }
	
private:
	TSharedRef<SDockTab> SpawnTab_MediaOutput(const FSpawnTabArgs& InArgs);
	TSharedRef<SDockTab> SpawnTab_MediaTree(const FSpawnTabArgs& InArgs);
	TSharedRef<SDockTab> SpawnTab_Details(const FSpawnTabArgs& InArgs);
	TSharedRef<SDockTab> SpawnTab_Timecode(const FSpawnTabArgs& InArgs);
	
	void OnSelectedMediaItemsChanged(const TArray<int32>& SelectedMediaSources, const TArray<int32>& SelectedMediaOutputs);
	void OnMediaOutputModified(UMediaOutput* InMediaOutput);
	void OnRestartCapturesNextTick();


	void OnPostPIEStarted(bool bIsSimulating);
	void OnPrePIEEnded(bool bIsSimulating);
	
	void OnMapChange(uint32 InMapFlags);
	void OnLevelActorsRemoved(AActor* InActor);
	void OnAssetsDeleted(const TArray<UClass*>& DeletedAssetClasses);
	void OnObjectPreEditChange(UObject* Object, const FEditPropertyChain& PropertyChain);
	void OnObjectModified(UObject* Object);
	
private:
	/** The media profile being edited by this editor */
	TObjectPtr<UMediaProfile> MediaProfileBeingEdited;

	TSharedPtr<SMediaProfileDetailsPanel> DetailsPanel;

	struct FLiveMediaCapture
	{
		TWeakObjectPtr<UMediaOutput> MediaOutput;
		TStrongObjectPtr<UMediaCapture> MediaCapture;
		TSharedPtr<FMediaFrameworkCaptureLevelEditorViewportClient> ViewportClient;
		TSharedPtr<FSceneViewport> Viewport;
	};
	
	/** List of any live media output captures that the media profile editor is managing */
	TArray<FLiveMediaCapture> LiveCaptures;

	/** List of media outputs whose capture needs to be restarted on the next engine tick */
	TSet<TWeakObjectPtr<UMediaOutput>> OutputsToRestartCapture;

	/** Raised when the object that stores the capture settings has changed */
	FSimpleMulticastDelegate OnCaptureSettingsObjectChanged;
	
	/** Handle for callback to restart any modified captures on the nextx engine tick */
	FTimerHandle RestartCapturesTimerHandle;
};
