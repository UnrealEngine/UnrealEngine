// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "MetaHumanCalibrationGeneratorOptions.h"
#include "MetaHumanCalibrationGeneratorConfig.h"

#include "../MetaHumanCalibrationGenerator.h"

#include "Style/MetaHumanCalibrationGeneratorStyle.h"

#include "IDetailsView.h"

#include "CaptureData.h"

#include "Framework/Commands/Commands.h"
#include "Framework/Commands/InputChord.h"

#include "Framework/Docking/WorkspaceItem.h"

#include "Widgets/SMetaHumanCalibrationImageViewer.h"

#include "SMetaHumanCalibrationGeneratorWindow.generated.h"

#define LOCTEXT_NAMESPACE "MetaHumanCalibration"

class FMetaHumanCalibrationWindowCommands
	: public TCommands<FMetaHumanCalibrationWindowCommands>
{
public:

	/** Default constructor. */
	FMetaHumanCalibrationWindowCommands()
		: TCommands<FMetaHumanCalibrationWindowCommands>(
			"MetaHumanCalibration",
			NSLOCTEXT("Contexts", "MetaHumanCalibration", "MetaHuman Calibration"),
			NAME_None, FAppStyle::GetAppStyleSetName()
		)
	{
	}

public:

	//~ TCommands interface
	virtual void RegisterCommands() override
	{
		UI_COMMAND(NewConfig, "New Config...", "Create new config", EUserInterfaceActionType::Button, FInputChord(EKeys::N, EModifierKey::Control));
		UI_COMMAND(OpenConfig, "Open Config...", "Open an existing config", EUserInterfaceActionType::Button, FInputChord(EKeys::O, EModifierKey::Control));
		UI_COMMAND(SaveConfig, "Save Config...", "Save config", EUserInterfaceActionType::Button, FInputChord(EKeys::S, EModifierKey::Control));
	}

public:
	/** Create new config. */
	TSharedPtr<FUICommandInfo> NewConfig;

	/** Open an existing config. */
	TSharedPtr<FUICommandInfo> OpenConfig;

	/** Save config. */
	TSharedPtr<FUICommandInfo> SaveConfig;
};

UCLASS()
class UMetaHumanCalibrationMenuContext : public UObject
{
	GENERATED_BODY()

public:

	TWeakPtr<class SMetaHumanCalibrationGeneratorWindow> Widget;
};

class SMetaHumanCalibrationGeneratorWindow : 
	public SCompoundWidget
{
public:

	SMetaHumanCalibrationGeneratorWindow();

	SLATE_BEGIN_ARGS(SMetaHumanCalibrationGeneratorWindow)
		: _CaptureData(nullptr)
		{
		}

		SLATE_ARGUMENT(UFootageCaptureData*, CaptureData)
		SLATE_ARGUMENT(TSharedPtr<FMetaHumanCalibrationGeneratorStyle>, Style)

	SLATE_END_ARGS()

	void Construct(const FArguments& InArgs, const TSharedPtr<SWindow>& OwningWindow, const TSharedRef<class SDockTab>& OwningTab);
	void SetCaptureData(UFootageCaptureData* InCaptureData);

	void OnClose();

private:

	FString GetDefaultPackagePath();
	void OnFrameSelectionChanged(int32 InFrame);

	void RegisterMainMenu();
	void RegisterCommandHandlers();

	void SetConfig(UMetaHumanCalibrationGeneratorConfig* InConfig);
	void NewConfig();
	void OpenConfig();
	void SaveConfig();

	void OnDetailsPropertyChanged(const FPropertyChangedEvent& InPropertyChangedEvent);

	void Execute();

	void RegisterImageViewerTabSpawner(TSharedRef<FTabManager> InTabManager, const TSharedRef<FWorkspaceItem> InWorkspaceItem);

	TSharedPtr<SMetaHumanCalibrationImageViewer> ImageViewer;
	TSharedPtr<IDetailsView> DetailsView;

	TStrongObjectPtr<UFootageCaptureData> CaptureData;

	TSharedPtr<FMetaHumanCalibrationGeneratorStyle> Style;

	TSharedRef<FUICommandList> ToolkitUICommandList;

	TStrongObjectPtr<UMetaHumanCalibrationGeneratorConfig> Config;
	TStrongObjectPtr<UMetaHumanCalibrationGeneratorOptions> Options;
	TStrongObjectPtr<UMetaHumanCalibrationGenerator> CalibrationGenerator;

	TSharedPtr<FTabManager> TabManager;
};

#undef LOCTEXT_NAMESPACE