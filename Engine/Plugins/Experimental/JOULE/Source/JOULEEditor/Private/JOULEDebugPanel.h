// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "CoreMinimal.h"
#include "Widgets/SCompoundWidget.h"
#include "Widgets/Input/SComboBox.h"
#include "JOULE/Viz/JouleVizServer.h"

namespace JOULE
{
	struct FJouleVizCapture;
}

class SBox;
class IStructureDetailsView;
class FStructOnScope;

enum class EJoulePanelDrawer : uint8
{
	None,
	Build,
	Settings
};

class SJOULEDebugPanel : public SCompoundWidget
{
public:
	SLATE_BEGIN_ARGS(SJOULEDebugPanel) { }

	SLATE_END_ARGS()

	/** Build the toolbar, the viewer overlay and the two drawers */
	void Construct(const FArguments& InArgs);

	virtual ~SJOULEDebugPanel() override;

	/** The module's run ended: refresh the labels; Play re-enables through the module's state */
	void OnRunFinished();

private:
	/** Re-read the retained captures, optionally jumping the selection to the newest one */
	void RefreshCaptures(bool bSwitchToNewest = false);

	/** Combo label for one capture: its name, event count and timestamp */
	FString MakeCaptureLabel(const TSharedPtr<JOULE::FJouleVizCapture>& Item) const;

	/** Row widget for one entry of the capture combo */
	TSharedRef<SWidget> MakeCaptureComboRow(TSharedPtr<JOULE::FJouleVizCapture> Item);

	/** Toolbar button that opens its drawer, or closes it when it is already active */
	TSharedRef<SWidget> MakeDrawerToggle(EJoulePanelDrawer Which, FText Label);

	/** Boot a server for the picked capture and point a fresh viewer at it */
	void OnCaptureSelected(TSharedPtr<JOULE::FJouleVizCapture> Item, ESelectInfo::Type SelectType);

	/** Tear down the current viewer and drop every capture */
	FReply OnClearClicked();

	/** Re-boot the server for the current capture and reopen the viewer */
	FReply OnReloadClicked();

	/** Recompute the selected capture's source mesh under the current editor config; the module owns the run */
	FReply OnPlayClicked();

	/** Prompt for a .cfg file, parse it into the editor config, and refresh the details view */
	FReply OnLoadConfigClicked();

	/** Prompt for a .cfg destination and write the current editor config to it */
	FReply OnSaveConfigClicked();

	FReply OnRebuildMeshPartitionsClicked();

	bool CanRebuildMeshPartitions() const;

	/** Saved/JOULE/Input if it exists, else empty */
	FString GetConfigDialogDefaultPath() const;

	/** The retained captures, as the combo's options source */
	TArray<TSharedPtr<JOULE::FJouleVizCapture>> Items;

	/** The capture picker */
	TSharedPtr<SComboBox<TSharedPtr<JOULE::FJouleVizCapture>>> CaptureCombo;

	/** The capture currently being viewed */
	TSharedPtr<JOULE::FJouleVizCapture> SelectedCapture;

	/** Cached label of the selection, never recomputed per-frame */
	FString SelectedLabel = TEXT("Select a capture...");

	/** Holds whichever web viewer is current */
	TSharedPtr<SBox> BrowserContainer;

	/** Details view over the editor config */
	TSharedPtr<IStructureDetailsView> ConfigView;

	/** Struct scope backing the config details view */
	TSharedPtr<FStructOnScope> ConfigStruct;

	/** The server bound to the selected capture */
	TUniquePtr<JOULE::FJouleVizServer> Server;

	/** Binding to the capture history's change delegate */
	FDelegateHandle HistoryHandle;

	/** Which drawer is floating over the viewer */
	EJoulePanelDrawer ActiveDrawer = EJoulePanelDrawer::None;
};
