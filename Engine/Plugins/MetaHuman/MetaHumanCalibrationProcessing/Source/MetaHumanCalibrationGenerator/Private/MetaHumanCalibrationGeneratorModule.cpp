// Copyright Epic Games, Inc. All Rights Reserved.

#include "Modules/ModuleManager.h"
#include "CaptureData.h"
#include "Widgets/SMetaHumanCalibrationGeneratorWindow.h"
#include "ContentBrowserMenuContexts.h"
#include "ToolMenu.h"
#include "ToolMenuDelegates.h"

#include "Framework/Docking/TabManager.h"
#include "Widgets/Docking/SDockTab.h"
#include "WorkspaceMenuStructureModule.h"
#include "WorkspaceMenuStructure.h"

#define LOCTEXT_NAMESPACE "MetaHumanCalibrationGeneratorModule"

class FMetaHumanCalibrationGeneratorModule : public IModuleInterface
{
private:

	static const FName TabName;

public:

	virtual void StartupModule() override
	{
		Style = MakeShared<FMetaHumanCalibrationGeneratorStyle>();

		RegisterTabSpawner();

		UToolMenu* Menu = UE::ContentBrowser::ExtendToolMenu_AssetContextMenu(UFootageCaptureData::StaticClass());
		FToolMenuSection& Section = Menu->FindOrAddSection("GetAssetActions");
		Section.AddDynamicEntry(NAME_None, FNewToolMenuSectionDelegate::CreateLambda([this](FToolMenuSection& InSection)
		{
			if (const UContentBrowserAssetContextMenuContext* Context = UContentBrowserAssetContextMenuContext::FindContextWithAssets(InSection))
			{
				const TAttribute<FText> Label = LOCTEXT("GenerateCalibration", "Generate Calibration");
				const TAttribute<FText> ToolTip = LOCTEXT("GenerateCalibration_Tooltip", "Generate calibration lens files for the stereo camera pair");
				const FSlateIcon Icon = FSlateIcon(TEXT("MetaHumanIdentityStyle"), TEXT("ClassIcon.FootageCaptureData"), TEXT("ClassIcon.FootageCaptureData"));
				
				FToolUIAction UIAction;
				UIAction.ExecuteAction = FToolMenuExecuteAction::CreateLambda([this](const FToolMenuContext& InContext)
				{
					const UContentBrowserAssetContextMenuContext* Context = UContentBrowserAssetContextMenuContext::FindContextWithAssets(InContext);

					UFootageCaptureData* FootageCaptureData = Context->LoadFirstSelectedObject<UFootageCaptureData>();
					if (FootageCaptureData)
					{
						FGlobalTabmanager::Get()->TryInvokeTab(TabName);
						GenerateCalibrationWindow->SetCaptureData(FootageCaptureData);
					}
				});
				InSection.AddMenuEntry("GenerateFootageCaptureDataCalibration", Label, ToolTip, Icon, UIAction);
			}
		}));
	}

	virtual void ShutdownModule() override
	{
		FGlobalTabmanager::Get()->UnregisterTabSpawner(TabName);

		Style = nullptr;
	}

private:

	void RegisterTabSpawner()
	{
		auto SpawnMainTab = [this](const FSpawnTabArgs& Args) -> TSharedRef<SDockTab>
			{
				const TSharedRef<SDockTab> DockTab = SNew(SDockTab)
					.Label(LOCTEXT("MainTabTitle", "Calibration Generator"))
					.TabRole(ETabRole::MajorTab)
					.OnTabClosed_Raw(this, &FMetaHumanCalibrationGeneratorModule::OnClose);

				DockTab->SetContent(
					SAssignNew(GenerateCalibrationWindow, SMetaHumanCalibrationGeneratorWindow, Args.GetOwnerWindow(), DockTab)
					.Style(Style)
				);

				return DockTab;
			};

		FGlobalTabmanager::Get()->RegisterNomadTabSpawner(TabName, FOnSpawnTab::CreateLambda(MoveTemp(SpawnMainTab)))
			.SetDisplayName(LOCTEXT("MainTabTitle", "Calibration Generator"))
			.SetTooltipText(LOCTEXT("CalibrationGeneratorToolTip", "Generate calibration from the calibration footage"))
			.SetAutoGenerateMenuEntry(false)
			.SetMenuType(ETabSpawnerMenuType::Hidden);
	}

	void OnClose(TSharedRef<SDockTab> InClosingTab)
	{
		if (GenerateCalibrationWindow)
		{
			GenerateCalibrationWindow->OnClose();
		}
	}

	TSharedPtr<SMetaHumanCalibrationGeneratorWindow> GenerateCalibrationWindow;
	TSharedPtr<FMetaHumanCalibrationGeneratorStyle> Style;
};

const FName FMetaHumanCalibrationGeneratorModule::TabName = TEXT("MetaHumanCalibration");

IMPLEMENT_MODULE(FMetaHumanCalibrationGeneratorModule, MetaHumanCalibrationGenerator)

#undef LOCTEXT_NAMESPACE