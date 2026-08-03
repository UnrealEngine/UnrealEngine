// Copyright Epic Games, Inc. All Rights Reserved.

#include "InstanceDataObjectFixupToolModule.h"

#include "InstanceDataObjectFixupToolStyle.h"
#include "SLoosePropertyFixupTool.h"
#include "WorkspaceMenuStructure.h"
#include "WorkspaceMenuStructureModule.h"
#include "Elements/Framework/TypedElementRegistry.h"
#include "Framework/Application/SlateApplication.h"
#include "HAL/IConsoleManager.h"
#include "Modules/ModuleManager.h"
#include "Widgets/Docking/SDockTab.h"

#define LOCTEXT_NAMESPACE "InstanceDataObjectFixupToolModule"

namespace InstanceDataObjectFixupToolModuleLocals
{
	const FName LoosePropertyFixupTabName("LoosePropertyFixupTool");

	bool bEnableLoosePropertyFixupTool = false;

	FAutoConsoleVariableRef CVarEnableLoosePropertyFixupTool(
		TEXT("IDO.LoosePropertyFixupTool.Enable"),
		bEnableLoosePropertyFixupTool,
		TEXT("Enable the loose property fixup tool, for reassigning or discarding saved data that no longer matches a type's properties."),
		ECVF_ReadOnly);
}

void FInstanceDataObjectFixupToolModule::StartupModule()
{
	FInstanceDataObjectFixupToolStyle::Initialize();

	if (IsLoosePropertyFixupToolEnabled())
	{
		RegisterTabSpawners();
	}
}

void FInstanceDataObjectFixupToolModule::ShutdownModule()
{
	UnregisterTabSpawners();
	FInstanceDataObjectFixupToolStyle::Shutdown();
}

void FInstanceDataObjectFixupToolModule::RegisterTabSpawners()
{
	FGlobalTabmanager::Get()->RegisterNomadTabSpawner(
		InstanceDataObjectFixupToolModuleLocals::LoosePropertyFixupTabName,
		FOnSpawnTab::CreateLambda([this](const FSpawnTabArgs& Args)
			{
				return CreateLoosePropertyFixupToolTab();
			}))
		.SetGroup(WorkspaceMenu::GetMenuStructure().GetToolsCategory())
		.SetDisplayName(LOCTEXT("LoosePropertyFixupTabTitle", "Property Fixup"))
		.SetTooltipText(LOCTEXT("LoosePropertyFixupTabTooltip", "Opens the Property Fixup tool"))
		.SetIcon(FSlateIcon(FAppStyle::GetAppStyleSetName(), "Icons.Convert"));
}

void FInstanceDataObjectFixupToolModule::UnregisterTabSpawners() const
{
	if (FSlateApplication::IsInitialized())
	{
		FGlobalTabmanager::Get()->UnregisterNomadTabSpawner(InstanceDataObjectFixupToolModuleLocals::LoosePropertyFixupTabName);
	}
}

TSharedRef<SDockTab> FInstanceDataObjectFixupToolModule::CreateLoosePropertyFixupToolTab() const
{
	const TSharedRef<SLoosePropertyFixupTool> FixupTool = SNew(SLoosePropertyFixupTool)
		.SelectedClassPath(PendingClassPath);

	TSharedRef<SDockTab> DockTab = SNew(SDockTab)
		.TabRole(ETabRole::NomadTab)
		[
			FixupTool
		];

	FixupTool->SetDockTab(DockTab);

	return DockTab;
}

bool FInstanceDataObjectFixupToolModule::IsLoosePropertyFixupToolEnabled() const
{
	return InstanceDataObjectFixupToolModuleLocals::bEnableLoosePropertyFixupTool;
}

void FInstanceDataObjectFixupToolModule::OpenLoosePropertyFixupTool(const TOptional<FTopLevelAssetPath>& ClassPath)
{
	if (!IsLoosePropertyFixupToolEnabled())
	{
		return;
	}

	PendingClassPath = ClassPath;

	if (const TSharedPtr<SDockTab> DockTab = FGlobalTabmanager::Get()->TryInvokeTab(InstanceDataObjectFixupToolModuleLocals::LoosePropertyFixupTabName))
	{
		DockTab->DrawAttention();
	}
}

#undef LOCTEXT_NAMESPACE

IMPLEMENT_MODULE(FInstanceDataObjectFixupToolModule, InstanceDataObjectFixupTool)
