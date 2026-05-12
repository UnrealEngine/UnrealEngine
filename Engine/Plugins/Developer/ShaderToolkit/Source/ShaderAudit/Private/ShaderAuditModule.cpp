// Copyright Epic Games, Inc. All Rights Reserved.

#include "ShaderAuditModule.h"

#include "Editor.h"
#include "Framework/Application/SlateApplication.h"
#include "Framework/Commands/UICommandList.h"
#include "Framework/MultiBox/MultiBoxBuilder.h"
#include "Modules/ModuleManager.h"
#include "ShaderAuditEditorSubsystem.h"
#include "Widgets/Docking/SDockTab.h"
#include "Widgets/SShaderAuditWidget.h"
#include "WorkspaceMenuStructure.h"
#include "WorkspaceMenuStructureModule.h"

#define LOCTEXT_NAMESPACE "ShaderAudit"

DEFINE_LOG_CATEGORY(LogShaderAudit);


void FShaderAuditEditorModule::StartupModule()
{

	const IWorkspaceMenuStructure& MenuStructure = WorkspaceMenu::GetMenuStructure();
	FGlobalTabmanager::Get()->RegisterNomadTabSpawner("ShaderAudit", FOnSpawnTab::CreateRaw(this, &FShaderAuditEditorModule::SpawnToolTab))
		.SetDisplayName(LOCTEXT("ShaderAuditLabel", "Shader Audit"))
		.SetTooltipText(LOCTEXT("ShaderAuditTooltip", "Inspect the builds shaders to find regressions and optimize."))
		.SetGroup(MenuStructure.GetToolsCategory())
		.SetIcon(FSlateIcon(FAppStyle::GetAppStyleSetName(), "MaterialEditor.ToggleMaterialStats.Tab"));
}

void FShaderAuditEditorModule::ShutdownModule()
{

	FGlobalTabmanager::Get()->UnregisterNomadTabSpawner("ShaderAudit");
}

TSharedRef<SDockTab> FShaderAuditEditorModule::SpawnToolTab(const FSpawnTabArgs& Args)
{
	TSharedRef<FUICommandList> CommandList = MakeShared<FUICommandList>();
	FToolBarBuilder ToolbarBuilder(CommandList, FMultiBoxCustomization::None);

	ToolbarBuilder.AddToolBarButton(
		FExecuteAction::CreateLambda([this]
			{
				if (AuditWidget.IsValid())
				{
					AuditWidget->ShowBrowserTab();
				}
			})
		, NAME_None
		, LOCTEXT("LoadSHK_Label", "Open SHK")
		, LOCTEXT("LoadSHK_Tooltip", "Browse NAS and cached SHK files.")
		, FSlateIcon(FAppStyle::GetAppStyleSetName(), "Icons.Open")
	);

	UShaderAuditEditorSubsystem* Subsystem = GEditor->GetEditorSubsystem<UShaderAuditEditorSubsystem>();
	check(Subsystem);

	// Bridge: forward subsystem's session-loaded event to the widget's generic delegate
	TSharedPtr<FOnSessionsChanged> SessionsChanged = MakeShared<FOnSessionsChanged>();
	FDelegateHandle SessionLoadedHandle = Subsystem->OnSessionLoaded().AddLambda([SessionsChanged]() { SessionsChanged->Broadcast(); });

	ToolbarBuilder.AddToolBarButton(
		FExecuteAction::CreateLambda([this]()
		{
			if (AuditWidget.IsValid())
			{
				AuditWidget->ShowDiffPicker();
			}
		})
		, NAME_None
		, LOCTEXT("Diff_Label", "Diff Sessions")
		, LOCTEXT("Diff_Tooltip", "Compare two loaded sessions side by side.")
		, FSlateIcon(FAppStyle::GetAppStyleSetName(), "Icons.Compare")
	);

	TSharedRef<SDockTab> Tab = SNew(SDockTab).TabRole(NomadTab);
	Tab->SetOnTabClosed(SDockTab::FOnTabClosedCallback::CreateLambda([SessionsChanged, SessionLoadedHandle](TSharedRef<SDockTab> ClosedTab)
	{
		ClosedTab->SetContent(SNullWidget::NullWidget); // destroy widget first
		if (UShaderAuditEditorSubsystem* Sub = GEditor->GetEditorSubsystem<UShaderAuditEditorSubsystem>())
		{
			Sub->OnSessionLoaded().Remove(SessionLoadedHandle);
		}
	}));
	Tab->SetContent(
		SNew(SVerticalBox)
		+ SVerticalBox::Slot()
		.AutoHeight()
		[
			ToolbarBuilder.MakeWidget()
		]
		+ SVerticalBox::Slot()
		.FillHeight(1.0f)
		[
			SAssignNew(AuditWidget, SShaderAuditWidget)
				.OnSessionsChangedEvent(SessionsChanged)
		]
	);

	return Tab;
}
IMPLEMENT_MODULE(FShaderAuditEditorModule, ShaderAudit)

#undef LOCTEXT_NAMESPACE
