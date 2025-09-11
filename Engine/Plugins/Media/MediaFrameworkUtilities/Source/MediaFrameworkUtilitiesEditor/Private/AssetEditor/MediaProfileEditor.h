// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"
#include "EditorViewportClient.h"
#include "ShowFlags.h"
#include "Toolkits/AssetEditorToolkit.h"

enum class EMediaCaptureState : uint8;
class SMediaFrameworkTimecodeGenlockHeader;
class SMediaProfileViewport;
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
	/** Stores objects necessary for rendering viewport camera captures to a widget */
	struct FViewportCapture
	{
		TWeakObjectPtr<UMediaOutput> MediaOutput;
		TSharedPtr<FLevelEditorViewportClient> ViewportClient;
		TSharedPtr<FSceneViewport> Viewport;
		TSharedPtr<SViewport> ViewportWidget;

		~FViewportCapture();
	};
	
	DECLARE_MULTICAST_DELEGATE_OneParam(FOnCaptureMethodChanged, UMediaOutput*)

private:
	/** Stores objects necessary for capturing the currently active editor viewport */
	struct FActiveEditorViewport
	{
		TWeakPtr<FSceneViewport> Viewport;
		TWeakPtr<IAssetViewport> ViewportInterface;

		struct
		{
			bool bRealTime = false;
			bool bSetListenerPosition = false;
			bool bDrawAxes = false;
			bool bDisableInput = false;
			bool bAllowCinematicControl = false;
			FEngineShowFlags EngineShowFlags = ESFIM_Editor;
			FEngineShowFlags LastEngineShowFlags = ESFIM_Game;
			FViewportStateGetter VisibilityDelegate;
		} CachedViewportFlags;

		FActiveEditorViewport(const TSharedPtr<FSceneViewport>& InViewport, const TSharedPtr<IAssetViewport>& InViewportInterface);
		~FActiveEditorViewport();
	};
	
	/** Stores objects necessary for performing a live capture of a media output */
	struct FLiveMediaCapture
	{
		TWeakObjectPtr<UMediaOutput> MediaOutput;
		TStrongObjectPtr<UMediaCapture> MediaCapture;
		TSharedPtr<FViewportCapture> ViewportCapture;
		TSharedPtr<FActiveEditorViewport> ActiveEditorViewport;
		EMediaCaptureState CaptureState;
	};
	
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

	/** Gets the media profile being edited */
	UMediaProfile* GetMediaProfile() const { return MediaProfileBeingEdited; }

	/** Closes all open media sources in the media profile */
	void CloseAllMediaSources();

	/** Returns a valid editor viewport that can be captured from, or null if there are none */
	TSharedPtr<FSceneViewport> GetActiveEditorViewport() const;
	
	/**
	 * Attempts to find an existing viewport capture for the specified media output, or creates one if one does not exist
	 * @param InMediaOutput The media output to find a viewport capture for
	 * @return The viewport capture, if found or created, or null if the media output does not have a viewport capture configured
	 */
	TSharedPtr<FViewportCapture> FindOrCreateViewportCapture(UMediaOutput* InMediaOutput);
	
	/** Determines if the specified media output is currently capturing */
	bool IsMediaOutputCapturing(UMediaOutput* InMediaOutput) const;

	/** Gets the current state of the live capture for the specified media output, or a null TOptional if there is no live capture */
	TOptional<EMediaCaptureState> GetMediaOutputCaptureState(UMediaOutput* InMediaOutput) const;
	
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

	/** Gets the delegate that is raised when the capture method is changed through the details panel for a media output */
	FOnCaptureMethodChanged& GetOnCaptureMethodChanged() { return OnCaptureMethodChanged; }
	
private:
	TSharedRef<SDockTab> SpawnTab_MediaOutput(const FSpawnTabArgs& InArgs);
	TSharedRef<SDockTab> SpawnTab_MediaTree(const FSpawnTabArgs& InArgs);
	TSharedRef<SDockTab> SpawnTab_Details(const FSpawnTabArgs& InArgs);
	TSharedRef<SDockTab> SpawnTab_Timecode(const FSpawnTabArgs& InArgs);

	void ExtendToolbar();

	/** Refreshes the selected media items, reopening media sources and outputs */
	void RefreshSelectedMediaItems(const TArray<int32>& InMediaSources,const TArray<int32>& InMediaOutputs);
	
	void OnMediaItemDeleted(UClass* InMediaType, int32 InMediaItemIndex);
	void OnSelectedMediaItemsChanged(const TArray<int32>& SelectedMediaSources, const TArray<int32>& SelectedMediaOutputs);
	void OnMediaOutputModified(UMediaOutput* InMediaOutput);
	void OnMediaCaptureStateChanged(UMediaCapture* InMediaCapture);
	void OnRestartCapturesNextTick();


	void OnPostPIEStarted(bool bIsSimulating);
	void OnPrePIEEnded(bool bIsSimulating);
	
	void OnMapChange(uint32 InMapFlags);
	void OnLevelActorsRemoved(AActor* InActor);
	void OnAssetsDeleted(const TArray<UClass*>& DeletedAssetClasses);
	void OnObjectPreEditChange(UObject* Object, const FEditPropertyChain& PropertyChain);
	void OnObjectModified(UObject* Object);
	void OnObjectPropertyChanged(UObject* InObject, FPropertyChangedEvent& InPropertyChangedEvent);
	void OnLevelViewportClientListChanged();

	/** Attempts to find an existing viewport capture for the specified viewport output info, or creates one if one does not exist */
	TSharedPtr<FViewportCapture> FindOrCreateViewportCaptureImpl(int32 ViewportOutputInfoIndex);

	/** Attempts to find an editor viewport to capture from (can be either a PIE viewport or a level editor viewport) */
	void GetActiveEditorViewportImpl(TSharedPtr<FSceneViewport>& OutSceneViewport, TSharedPtr<IAssetViewport>& OutViewportInterface) const;

	/** Closes the live media capture and performs any necessary cleanup */
	void CloseLiveCapture(FLiveMediaCapture& InLiveCapture);
	
private:
	/** The media profile being edited by this editor */
	TObjectPtr<UMediaProfile> MediaProfileBeingEdited;

	TSharedPtr<SMediaProfileDetailsPanel> DetailsPanel;
	TSharedPtr<SMediaProfileViewport> ViewportPanel;
	
	/** Timecode/Genlock header widget that is displayed in the editor's primary toolbar */
	TSharedPtr<SMediaFrameworkTimecodeGenlockHeader> TimecodeToolbarEntry;

	/**
	 * A map that stores the viewport captures for specific media capture camera viewport outputs.
	 * There are two ways a viewport capture is consumed:
	 *     When a media output is being displayed in the media profile editor viewport
	 *     When a media output is actively being captured.
	 * To avoid having to create duplicate media capture structs for each consumer, store active captures here
	 * that can be consumed by either or both the viewport and the live media capture. Further, store viewport
	 * captures using weak pointers so that when all consumers of a viewport capture release their viewport capture pointers,
	 * the viewport captures are cleaned up, with the invalid weak pointers cleaned up at the next opportunity
	 */
	TMap<int32, TWeakPtr<FViewportCapture>> ActiveViewportCaptures;
	
	/** List of any live media output captures that the media profile editor is managing */
	TArray<FLiveMediaCapture> LiveCaptures;

	/** List of media outputs whose capture needs to be restarted on the next engine tick */
	TSet<TWeakObjectPtr<UMediaOutput>> OutputsToRestartCapture;

	/** Raised when the object that stores the capture settings has changed */
	FSimpleMulticastDelegate OnCaptureSettingsObjectChanged;

	/** Raised when the capture method is changed on a media output through the details panel */
	FOnCaptureMethodChanged OnCaptureMethodChanged;
	
	/** Handle for callback to restart any modified captures on the next engine tick */
	FTimerHandle RestartCapturesTimerHandle;
};
