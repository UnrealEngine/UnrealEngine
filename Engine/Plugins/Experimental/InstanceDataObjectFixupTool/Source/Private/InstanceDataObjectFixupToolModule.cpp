// Copyright Epic Games, Inc. All Rights Reserved.

#include "InstanceDataObjectFixupToolModule.h"

#include "DataRecoveryTool.h"
#include "DataRecoveryToolStyleSheet.h"
#include "InstanceDataObjectFixupTool.h"
#include "WorkspaceMenuStructure.h"
#include "WorkspaceMenuStructureModule.h"
#include "Elements/Framework/TypedElementRegistry.h"
#include "Framework/Application/SlateApplication.h"
#include "Modules/ModuleManager.h"
#include "Widgets/Docking/SDockTab.h"

#define LOCTEXT_NAMESPACE "InstanceDataObjectFixupToolModule"

void FInstanceDataObjectFixupToolModule::StartupModule()
{
}

void FInstanceDataObjectFixupToolModule::ShutdownModule()
{
	using namespace UE::DataRecoveryTool::StyleSheet;

	if (FSlateApplication::IsInitialized())
	{
		FGlobalTabmanager::Get()->UnregisterNomadTabSpawner(Dialog::DataRecoveryToolDialogName);
	}
}

TSharedRef<SDockTab> FInstanceDataObjectFixupToolModule::CreateDataRecoveryToolTab(TOptional<FTopLevelAssetPath> ClassPath) const
{
	const TSharedRef<SDataRecoveryTool> DataRecoveryTool = SNew(SDataRecoveryTool)
		.SelectedClassPath(ClassPath);

	TSharedRef<SDockTab> DockTab = SNew(SDockTab)
		.TabRole(ETabRole::NomadTab)
		[
			DataRecoveryTool
		];

	DataRecoveryTool->SetDockTab(DockTab);

	return DockTab;
}

void FInstanceDataObjectFixupToolModule::CreateDataRecoveryToolDialog(const UObject* Instance, const UObject* /*Owner = nullptr*/) const
{
	using namespace UE::DataRecoveryTool::StyleSheet;

	FGlobalTabmanager::Get()->RegisterNomadTabSpawner(Dialog::DataRecoveryToolDialogName, FOnSpawnTab::CreateLambda(
		[Instance](const FSpawnTabArgs& TabArgs)
		{
			TOptional<FTopLevelAssetPath> ClassPath = Instance ? Instance->GetClass()->GetClassPathName() : TOptional<FTopLevelAssetPath>{};

			return Get().CreateDataRecoveryToolTab(ClassPath);
		}))
		.SetIcon(FSlateIcon(FAppStyle::GetAppStyleSetName(), Tab::Icon))
		.SetDisplayName(Tab::DisplayName)
		.SetGroup(WorkspaceMenu::GetMenuStructure().GetToolsCategory())
		.SetMenuType(ETabSpawnerMenuType::Hidden);

	if (const TSharedPtr<SDockTab> DockTab = FGlobalTabmanager::Get()->TryInvokeTab(FTabId(Dialog::DataRecoveryToolDialogName)))
	{
		DockTab->DrawAttention();
	}
}

#undef LOCTEXT_NAMESPACE

IMPLEMENT_MODULE(FInstanceDataObjectFixupToolModule, InstanceDataObjectFixupTool)
