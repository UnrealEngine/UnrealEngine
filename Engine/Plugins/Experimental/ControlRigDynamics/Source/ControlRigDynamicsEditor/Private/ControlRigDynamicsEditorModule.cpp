// Copyright Epic Games, Inc. All Rights Reserved.

#include "ControlRigDynamicsEditorModule.h"
#include "SControlRigDynamicsDebugWidget.h"

#include "Framework/Docking/TabManager.h"
#include "Modules/ModuleManager.h"
#include "Styling/AppStyle.h"
#include "ToolMenus.h"
#include "Widgets/Docking/SDockTab.h"
#include "WorkspaceMenuStructure.h"
#include "WorkspaceMenuStructureModule.h"

#define LOCTEXT_NAMESPACE "FControlRigDynamicsEditorModule"

namespace ControlRigDynamicsEditorModulePrivate
{
	static const FName DebugTabID(TEXT("ControlRigDynamicsDebug"));
}

//======================================================================================================================
void FControlRigDynamicsEditorModule::StartupModule()
{
	using namespace ControlRigDynamicsEditorModulePrivate;

	const FSlateIcon TabIcon(FAppStyle::GetAppStyleSetName(), "Icons.Settings");

	FGlobalTabmanager::Get()->RegisterNomadTabSpawner(
			DebugTabID,
			FOnSpawnTab::CreateRaw(this, &FControlRigDynamicsEditorModule::OnSpawnDebugTab))
		.SetDisplayName(LOCTEXT("DebugTabTitle", "ControlRig Dynamics Debug"))
		.SetTooltipText(LOCTEXT("DebugTabTooltip",
			"Opens the ControlRig Dynamics debug panel: toggle visualization, override solver time-step settings, etc."))
		.SetGroup(WorkspaceMenu::GetMenuStructure().GetDeveloperToolsDebugCategory())
		.SetIcon(TabIcon);

	// Extend the Control Rig asset editor's toolbar with a button that opens the debug tab.
	UToolMenus::RegisterStartupCallback(FSimpleMulticastDelegate::FDelegate::CreateRaw(
		this, &FControlRigDynamicsEditorModule::RegisterMenus));
}

//======================================================================================================================
void FControlRigDynamicsEditorModule::ShutdownModule()
{
	using namespace ControlRigDynamicsEditorModulePrivate;

	UToolMenus::UnRegisterStartupCallback(this);
	UToolMenus::UnregisterOwner(this);

	FGlobalTabmanager::Get()->UnregisterNomadTabSpawner(DebugTabID);
}

//======================================================================================================================
void FControlRigDynamicsEditorModule::RegisterMenus()
{
	using namespace ControlRigDynamicsEditorModulePrivate;

	FToolMenuOwnerScoped OwnerScoped(this);

	UToolMenu* ControlRigToolBar = UToolMenus::Get()->ExtendMenu("AssetEditor.ControlRigEditor.ToolBar");
	if (!ControlRigToolBar)
	{
		return;
	}

	FToolMenuSection& Section = ControlRigToolBar->FindOrAddSection("ControlRigDynamicsDebug");

	Section.AddEntry(FToolMenuEntry::InitToolBarButton(
		"OpenControlRigDynamicsDebug",
		FUIAction(FExecuteAction::CreateLambda([TabID = DebugTabID]()
		{
			FGlobalTabmanager::Get()->TryInvokeTab(FTabId(TabID));
		})),
		LOCTEXT("ToolBarButtonLabel", "Dynamics Debug"),
		LOCTEXT("ToolBarButtonTooltip", "Open the ControlRig Dynamics debug panel."),
		FSlateIcon(FAppStyle::GetAppStyleSetName(), "Icons.Settings")));
}

//======================================================================================================================
TSharedRef<SDockTab> FControlRigDynamicsEditorModule::OnSpawnDebugTab(const FSpawnTabArgs& /*SpawnTabArgs*/)
{
	return SNew(SDockTab)
		.TabRole(ETabRole::NomadTab)
		.Label(LOCTEXT("DebugTabTitle", "ControlRig Dynamics Debug"))
		[
			SNew(SControlRigDynamicsDebugWidget)
		];
}

#undef LOCTEXT_NAMESPACE

IMPLEMENT_MODULE(FControlRigDynamicsEditorModule, ControlRigDynamicsEditor)
