// Copyright Epic Games, Inc. All Rights Reserved.

#include "EaseCurveToolModule.h"
#include "ContentBrowserModule.h"
#include "EaseCurveEditorExtension.h"
#include "EaseCurveStyle.h"
#include "EaseCurveToolCommands.h"
#include "EaseCurveToolExtender.h"
#include "Framework/MultiBox/MultiBoxExtender.h"
#include "ICurveEditorModule.h"
#include "Menus/EaseCurveLibraryMenu.h"

void FEaseCurveToolModule::StartupModule()
{
	using namespace UE::EaseCurveTool;

	FEaseCurveToolCommands::Register();

	// Ensure singleton instances are created
	FEaseCurveStyle::Get();
	FEaseCurveToolExtender::Get();

	RegisterContentBrowserExtender();
	RegisterCurveEditorExtender();
}

void FEaseCurveToolModule::ShutdownModule()
{
	UnregisterCurveEditorExtender();
	UnregisterContentBrowserExtender();

	FEaseCurveToolCommands::Unregister();
}

void FEaseCurveToolModule::RegisterContentBrowserExtender()
{
	FContentBrowserModule& ContentBrowserModule = FModuleManager::LoadModuleChecked<FContentBrowserModule>(TEXT("ContentBrowser"));
	TArray<FContentBrowserMenuExtender_SelectedAssets>& AssetMenuExtenders = ContentBrowserModule.GetAllAssetViewContextMenuExtenders();

	AssetMenuExtenders.Add(FContentBrowserMenuExtender_SelectedAssets::CreateStatic(&UE::EaseCurveTool::FEaseCurveLibraryMenu::OnExtendContentBrowserAssetSelectionMenu));
	ContentBrowserExtenderHandle = AssetMenuExtenders.Last().GetHandle();
}

void FEaseCurveToolModule::UnregisterContentBrowserExtender()
{
	if (!ContentBrowserExtenderHandle.IsValid()
		|| !FModuleManager::Get().IsModuleLoaded(TEXT("ContentBrowser")))
	{
		return;
	}

	FContentBrowserModule& ContentBrowserModule = FModuleManager::LoadModuleChecked<FContentBrowserModule>(TEXT("ContentBrowser"));
	TArray<FContentBrowserMenuExtender_SelectedAssets>& AssetMenuExtenders = ContentBrowserModule.GetAllAssetViewContextMenuExtenders();

	AssetMenuExtenders.RemoveAll([this](const FContentBrowserMenuExtender_SelectedAssets& InDelegate)
		{
			return InDelegate.GetHandle() == ContentBrowserExtenderHandle;
		});
	ContentBrowserExtenderHandle.Reset();
}

void FEaseCurveToolModule::RegisterCurveEditorExtender()
{
	using namespace UE::EaseCurveTool;

	ICurveEditorModule& CurveEditorModule = FModuleManager::LoadModuleChecked<ICurveEditorModule>(TEXT("CurveEditor"));

	CurveEditorExtenderHandle = CurveEditorModule.RegisterEditorExtension(
		FOnCreateCurveEditorExtension::CreateLambda([](TWeakPtr<FCurveEditor> InCurveEditor)
		{
			return MakeShared<FEaseCurveEditorExtension>(InCurveEditor);
		}));
}

void FEaseCurveToolModule::UnregisterCurveEditorExtender()
{
	if (!CurveEditorExtenderHandle.IsValid()
		|| !FModuleManager::Get().IsModuleLoaded(TEXT("CurveEditor")))
	{
		return;
	}

	ICurveEditorModule& CurveEditorModule = FModuleManager::LoadModuleChecked<ICurveEditorModule>(TEXT("CurveEditor"));

	CurveEditorModule.UnregisterEditorExtension(CurveEditorExtenderHandle);
	CurveEditorExtenderHandle.Reset();
}

IMPLEMENT_MODULE(FEaseCurveToolModule, EaseCurveTool)
