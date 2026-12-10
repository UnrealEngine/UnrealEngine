// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "AssetTypeActions_VerseClass.h"

#include "AssetToolsModule.h"
#include "Framework/Commands/UIAction.h"
#include "ISolarisEditorModule.h"
#include "ISolarisIde.h"
#include "ISolarisEditorModule.h"
#include "SolarisLoadCompilerModule.h"
#include "Textures/SlateIcon.h"
#include "ToolMenuSection.h"
#include "uLang/Common/Text/FilePathUtils.h"
#include "uLang/Syntax/VstNode.h"
#include "uLang/Toolchain/ProgramBuildManager.h"
#include "ULangUEUtils.h"
#include "VerseVM/VVMVerseClass.h"
#include "AssetToolsModule.h"
#include "AssetTypeActivationOpenedMethod.h"

#define LOCTEXT_NAMESPACE "AssetTypeActions"

DEFINE_LOG_CATEGORY(LogAssetTypeActions_VerseClass);

UClass* FAssetTypeActions_VerseClass::GetSupportedClass() const
{
	return UVerseClass::StaticClass();
}

TWeakPtr<IClassTypeActions> FAssetTypeActions_VerseClass::GetClassTypeActions(const FAssetData& AssetData) const
{
	static const FName NAME_ParentClass = "ParentClass";
	static const FName NAME_NativeParentClass = "NativeParentClass";

	// Use asset tags to avoid needing to load the asset
	FString ParentClassName;
	if (!AssetData.GetTagValue(NAME_NativeParentClass, ParentClassName))
	{
		AssetData.GetTagValue(NAME_ParentClass, ParentClassName);
	}

	UClass* ParentClass = nullptr;
	if (!ParentClassName.IsEmpty() && ParentClassName != TEXT("None"))
	{
		ParentClass = UClass::TryFindTypeSlow<UClass>(FPackageName::ExportTextPathToObjectPath(ParentClassName));
	}

	if (ParentClass)
	{
		FAssetToolsModule& AssetToolsModule = FAssetToolsModule::GetModule();
		return AssetToolsModule.Get().GetClassTypeActionsForClass(ParentClass);
	}

	return nullptr;
}

bool FAssetTypeActions_VerseClass::HasActions(const TArray<UObject*>& InObjects) const
{
	TArray<TWeakObjectPtr<UVerseClass>> VerseClasses = GetTypedWeakObjectPtrs<UVerseClass>(InObjects);
	return VerseClasses.Num() > 0;
}

void FAssetTypeActions_VerseClass::GetActions(const TArray<UObject*>& InObjects, FToolMenuSection& Section)
{
	TArray<TWeakObjectPtr<UClass>> VerseClasses = GetTypedWeakObjectPtrs<UClass>(InObjects);
	UClass* VerseClass = VerseClasses.Num() > 0 ? VerseClasses[0].Get() : nullptr;
	if (!VerseClass)
	{
		return;
	}

	Section.AddMenuEntry(
		"VerseClass_OpenVSCodeWorkspace",
		LOCTEXT("VerseClass_OpenVSCodeWorkspace", "Open Definition In Visual Studio Code"),
		LOCTEXT("VerseClass_OpenVSCodeWorkspaceTooltip", "Opens the file which defines this class in Visual Studio Code, if it is installed"),
		FSlateIcon(),
		FUIAction(
			FExecuteAction::CreateLambda([VerseClass]()
				{
					ISolarisEditorModule& EditorModule = ISolarisEditorModule::Get();
					EditorModule.OpenVerseClassInCurrentProject(VerseClass);
				}),
			FCanExecuteAction::CreateLambda([VerseClass]()
				{
					ISolarisEditorModule& EditorModule = ISolarisEditorModule::Get();
					return EditorModule.CanOpenVerseClassInCurrentProject(VerseClass);
				})
		)
	);
}

void FAssetTypeActions_VerseClass::OpenAssetEditor(const TArray<UObject*>& InObjects, TSharedPtr<IToolkitHost> EditWithinLevelEditor)
{
	OpenAssetEditor(InObjects, EAssetTypeActivationOpenedMethod::Edit, EditWithinLevelEditor);
}

void FAssetTypeActions_VerseClass::OpenAssetEditor(const TArray<UObject*>& InObjects, const EAssetTypeActivationOpenedMethod OpenedMethod, TSharedPtr<IToolkitHost> EditWithinLevelEditor)
{
	TArray<TWeakObjectPtr<UClass>> VerseClasses = GetTypedWeakObjectPtrs<UClass>(InObjects);
	UClass* VerseClass = VerseClasses.Num() > 0 ? VerseClasses[0].Get() : nullptr;
	if (!VerseClass)
	{
		return;
	}

	ISolarisEditorModule& EditorModule = ISolarisEditorModule::Get();

	if (EditorModule.CanOpenVerseClassInCurrentProject(VerseClass))
	{
		EditorModule.OpenVerseClassInCurrentProject(VerseClass);
	}
	else
	{
		UE_LOGF(LogAssetTypeActions_VerseClass, Warning, "Unable to open Verse Class for Edit.");
	}
}

bool FAssetTypeActions_VerseClass::SupportsOpenedMethod(const EAssetTypeActivationOpenedMethod OpenedMethod) const
{
	return OpenedMethod == EAssetTypeActivationOpenedMethod::Edit || OpenedMethod == EAssetTypeActivationOpenedMethod::View;
}

const TArray<FText>& FAssetTypeActions_VerseClass::GetSubMenus() const
{
	static const TArray<FText> SubMenus
	{
		FText(LOCTEXT("AssetVerseSubMenu", "Verse"))
	};

	return SubMenus;
}

#undef LOCTEXT_NAMESPACE
