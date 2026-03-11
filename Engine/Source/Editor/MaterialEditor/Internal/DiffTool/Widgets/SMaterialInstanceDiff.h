// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "AssetDefinition.h"
#include "CoreMinimal.h"
#include "DiffControl.h"
#include "Materials/MaterialInstance.h"
#include "DiffTool/MaterialInstanceDiffPanel.h"
#include "Widgets/SCompoundWidget.h"

#define UE_API MATERIALEDITOR_API

class IDetailsView;
enum class EAssetEditorCloseReason : uint8;

/* Visual Diff between two Material Instances */
class SMaterialInstanceDiff : public SCompoundWidget
{
public:
	SLATE_BEGIN_ARGS(SMaterialInstanceDiff) {}
		SLATE_ARGUMENT(TObjectPtr<UMaterialInstance>, OldMaterialInstance)
		SLATE_ARGUMENT(TObjectPtr<UMaterialInstance>, NewMaterialInstance)
		SLATE_ARGUMENT(FRevisionInfo, OldRevision)
		SLATE_ARGUMENT(FRevisionInfo, NewRevision)
		SLATE_ARGUMENT(TSharedPtr<SWindow>, ParentWindow)
	SLATE_END_ARGS()

	UE_API void Construct(const FArguments& InArgs);
	UE_API virtual ~SMaterialInstanceDiff() override;

	/** Helper function for generating an empty widget */
	static UE_API TSharedRef<SWidget> DefaultEmptyPanel();

	/** Helper function to create a window that holds a diff widget */
	static UE_API TSharedPtr<SWindow> CreateDiffWindow(FText WindowTitle, TObjectPtr<UMaterialInstance>  OldMaterialInstance, TObjectPtr<UMaterialInstance>  NewMaterialInstance, const FRevisionInfo& OldRevision, const FRevisionInfo& NewRevision);

	/** Helper function to create a window that holds a diff widget (default window title) */
	static UE_API TSharedPtr<SWindow> CreateDiffWindow(TObjectPtr<UMaterialInstance>  OldMaterialInstance, TObjectPtr<UMaterialInstance>  NewMaterialInstance, const FRevisionInfo& OldRevision, const FRevisionInfo& NewRevision, const UClass* ObjectClass);

	DECLARE_MULTICAST_DELEGATE_OneParam(FOnWindowClosedEvent, TSharedRef<SMaterialInstanceDiff>)
	FOnWindowClosedEvent OnWindowClosedEvent;

protected:
	/** User toggles the option to show/hide preview viewports */
	UE_API void ToggleViewport();

	/** Get the image to show for the toggle viewport option */
	UE_API FSlateIcon GetViewportImage() const;

	/** Called when editor may need to be closed */
	UE_API void OnCloseAssetEditor(UObject* Asset, EAssetEditorCloseReason CloseReason);

	struct FMaterialInstanceDiffControl
	{
		FMaterialInstanceDiffControl()
			: Widget()
			, DiffControl(nullptr)
		{
		}

		TSharedPtr<SWidget> Widget;
		TSharedPtr<IDiffControl> DiffControl;
	};

	/** Accessor and event handler for toggling between diff view modes - only details mode for now: */
	UE_API void SetCurrentMode(FName NewMode);

	FName GetCurrentMode() const { return CurrentMode; }

	UE_API void OnModeChanged(const FName& InNewViewMode) const;

	FName CurrentMode;

	FMaterialInstanceDiffPanel PanelOld, PanelNew;

	/** If the preview Viewports should be shown */
	bool bShowViewport = true;

	/** Contents widget that we swap when mode changes (defaults, components, etc) */
	TSharedPtr<SBox> ModeContents;

	/** Stored references to widgets used to display various parts of a blueprint, from the mode name */
	TMap<FName, FMaterialInstanceDiffControl> ModePanels;

	/** A pointer to the window holding this */
	TWeakPtr<SWindow> WeakParentWindow;

	FDelegateHandle AssetEditorCloseDelegate;

private:
	void AddMaterialInstanceDetailCustomization(const TSharedRef<IDetailsView>& DetailsView);
};

#undef UE_API
