// Copyright Epic Games, Inc. All Rights Reserved.

#include "InstanceDataObjectFixupToolModule.h"

#include "DataRecoveryTool.h"
#include "DataRecoveryToolStyleSheet.h"
#include "WorkspaceMenuStructure.h"
#include "WorkspaceMenuStructureModule.h"
#include "Elements/Framework/TypedElementRegistry.h"
#include "Framework/Application/SlateApplication.h"
#include "Modules/ModuleManager.h"
#include "Widgets/Docking/SDockTab.h"

#define LOCTEXT_NAMESPACE "InstanceDataObjectFixupToolModule"

static const TCHAR* CVarEnableDataRecoveryToolName = TEXT("IDO.EnableDataRecoveryTool");

void FInstanceDataObjectFixupToolModule::StartupModule()
{
	if (!FModuleManager::Get().IsModuleLoaded("EntityEditor"))
	{
		FModuleManager::Get().LoadModuleChecked("EntityEditor");
	}

	CVarEnableDataRecoveryTool = IConsoleManager::Get().FindConsoleVariable(CVarEnableDataRecoveryToolName);
	if (!CVarEnableDataRecoveryTool)
	{
		return;
	}

	CVarChangedHandle =
		CVarEnableDataRecoveryTool->AsVariable()->OnChangedDelegate()
        .AddRaw(this, &FInstanceDataObjectFixupToolModule::OnCVarChanged);

	OnCVarChanged(CVarEnableDataRecoveryTool);
}

void FInstanceDataObjectFixupToolModule::OnCVarChanged(IConsoleVariable* Var)
{
	Var->GetBool() == true ? RegisterTabSpawners() : UnregisterTabSpawners();
}

void FInstanceDataObjectFixupToolModule::RegisterTabSpawners(const TOptional<FTopLevelAssetPath>& ClassPath) const
{
	using namespace UE::DataRecoveryTool::StyleSheet;

	FGlobalTabmanager::Get()->RegisterNomadTabSpawner(
		Dialog::DataRecoveryToolDialogName,
		FOnSpawnTab::CreateLambda([this, ClassPath](const FSpawnTabArgs& Args)
			{
				return CreateDataRecoveryToolTab(ClassPath);
			}))
		.SetGroup(WorkspaceMenu::GetMenuStructure().GetToolsCategory())
		.SetDisplayName(LOCTEXT("DataRecoveryTool_DisplayName", "Data Recovery Tool"))
		.SetTooltipText(LOCTEXT("DataRecoveryTool_DisplayNameToolTip", "Opens the Data recovery Tool"))
		.SetIcon(FSlateIcon(FAppStyle::GetAppStyleSetName(), Tab::Icon));
}

void FInstanceDataObjectFixupToolModule::UnregisterTabSpawners() const
{
	using namespace UE::DataRecoveryTool::StyleSheet;

	if (FSlateApplication::IsInitialized())
	{
		FGlobalTabmanager::Get()->UnregisterNomadTabSpawner(Dialog::DataRecoveryToolDialogName);
	}
}

void FInstanceDataObjectFixupToolModule::ShutdownModule()
{
	UnregisterTabSpawners();
	if (!CVarEnableDataRecoveryTool)
	{
		CVarEnableDataRecoveryTool->AsVariable()->OnChangedDelegate().Remove(CVarChangedHandle);
		CVarEnableDataRecoveryTool = nullptr;
	}
	
	CVarChangedHandle.Reset();
}

TSharedRef<SDockTab> FInstanceDataObjectFixupToolModule::CreateDataRecoveryToolTab(const TOptional<FTopLevelAssetPath>& ClassPath) const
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

void FInstanceDataObjectFixupToolModule::CreateDataRecoveryToolDialog(const TOptional<FTopLevelAssetPath>& ClassPath) const
{
	using namespace UE::DataRecoveryTool::StyleSheet;

	RegisterTabSpawners(ClassPath);

	if (const TSharedPtr<SDockTab> DockTab = FGlobalTabmanager::Get()->TryInvokeTab(FTabId(Dialog::DataRecoveryToolDialogName)))
	{
		DockTab->DrawAttention();
	}
}

#undef LOCTEXT_NAMESPACE

IMPLEMENT_MODULE(FInstanceDataObjectFixupToolModule, InstanceDataObjectFixupTool)
