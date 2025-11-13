// Copyright Epic Games, Inc. All Rights Reserved.

#include "SandboxedEditingApp.h"

#include "Internationalization/Text.h"
#include "ToolMenus.h"
#include "Widgets/SSandboxStatusBarWidget.h"

namespace UE::SandboxedEditing
{
namespace Private
{
static TSharedRef<SWidget> CreateStatusBarWidget(const TSharedRef<FSandboxSystemViewModel>& InViewModel, const FCommandMappings& InCommandMappings)
{
	return SNew(SSandboxStatusBarWidget, InViewModel, InCommandMappings.GetCommandList());
}
	
static void RegisterStatusBar(const TSharedRef<FSandboxSystemViewModel>& InViewModel, const FCommandMappings& InCommandMappings)
{
	UToolMenu* Menu = UToolMenus::Get()->ExtendMenu(TEXT("LevelEditor.StatusBar.ToolBar"));
	FToolMenuSection& AssetManagementSection = Menu->AddSection(
		TEXT("Asset Management"), FText::GetEmpty(), FToolMenuInsert(NAME_None, EToolMenuInsertType::First)
		);

	AssetManagementSection.AddEntry(
		FToolMenuEntry::InitWidget(TEXT("SandboxStatusBar"), CreateStatusBarWidget(InViewModel, InCommandMappings), FText::GetEmpty(), true, false)
	);
}
}

FSandboxedEditingApp::FSandboxedEditingApp()
	: SandboxViewModel(MakeShared<FSandboxSystemViewModel>())
	, CommandMappings(SandboxViewModel)
{
	FCoreDelegates::OnPostEngineInit.AddLambda([this]
	{
		Private::RegisterStatusBar(SandboxViewModel, CommandMappings);
	});
}
}
