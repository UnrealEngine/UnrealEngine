// Copyright Epic Games, Inc. All Rights Reserved.

#include "LiveLinkHubApplicationMode.h"

#include "LiveLinkHubApplicationBase.h"
#include "UI/Widgets/SLiveLinkHubSettings.h"
#include "WorkflowOrientedApp/WorkflowCentricApplication.h"
#include "ToolMenus.h"

const FName ILiveLinkHubApplicationModeFactory::ModularFeatureName = "LiveLinkHubApplicationModeFactory";
const FName FLiveLinkHubApplicationMode::FileMenuExtensionPoint = "LiveLinkHubFileMenu";


TSharedRef<class FLiveLinkHubApplicationMode> ILiveLinkHubApplicationModeFactory::CreateApplicationMode(TSharedPtr<FWorkflowCentricApplication> InApp)
{
	// Using MakeShareable here in order to call the private FLiveLinkHubApplicationMode constructor which is available to use since this class is a friend of it.
	return MakeShareable(new FLiveLinkHubApplicationMode());
};


FLiveLinkHubApplicationMode::FLiveLinkHubApplicationMode(FName InApplicationMode, FText InDisplayName, TSharedPtr<FLiveLinkHubApplicationBase> InApp)
	: FApplicationMode(InApplicationMode)
{
	LayoutIni = TEXT("LiveLinkHubLayout");
	WeakApp = InApp;
	DisplayName = InDisplayName;

	WorkspaceMenuCategory = FWorkspaceItem::NewGroup(InDisplayName);
}

TArray<TSharedRef<SWidget>> FLiveLinkHubApplicationMode::GetToolbarWidgets()
{
	TArray<TSharedRef<SWidget>> Widgets = GetToolbarWidgets_Impl();

	// LiveLinkHub Settings should always be last.
	Widgets.Add(SNew(SLiveLinkHubSettings));

	return Widgets;
}

void FLiveLinkHubApplicationMode::PostActivateMode()
{
	FToolMenuOwnerScoped OwnerScoped(GetModeName());

	TArray<TSharedRef<SWidget>> Widgets = GetStatusBarWidgets_Impl();

	UToolMenu* Menu = UToolMenus::Get()->ExtendMenu(TEXT("LiveLinkHub.ToolBar"));
	FToolMenuSection& SessionConfigSection = Menu->AddSection(TEXT("ModeWidgets"), FText::GetEmpty(), FToolMenuInsert(NAME_None, EToolMenuInsertType::First));

	for (const TSharedRef<SWidget>& Widget : Widgets)
	{
		SessionConfigSection.AddEntry(
			FToolMenuEntry::InitWidget(TEXT("ModeWidget"), Widget, FText::GetEmpty(), true, false)
		);
	}
}

void FLiveLinkHubApplicationMode::PreDeactivateMode()
{
	UToolMenus::Get()->UnregisterOwner(GetModeName());
}

