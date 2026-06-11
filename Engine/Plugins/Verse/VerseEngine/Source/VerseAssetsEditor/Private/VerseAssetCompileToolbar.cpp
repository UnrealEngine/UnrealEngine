// Copyright Epic Games, Inc. All Rights Reserved.

#include "VerseAssetCompileToolbar.h"

#include "ISolarisEditorModule.h"
#include "NiagaraEditorModule.h"
#include "NiagaraSystem.h"
#include "SolarisEditorStyle.h"
#include "ToolMenus.h"

#include "Framework/Commands/UIAction.h"
#include "Framework/MultiBox/MultiBoxBuilder.h"
#include "Framework/MultiBox/MultiBoxExtender.h"
#include "Modules/ModuleManager.h"
#include "Textures/SlateIcon.h"
#include "Toolkits/AssetEditorToolkit.h"

#define LOCTEXT_NAMESPACE "VerseCompileToolbar"

FDelegateHandle FVerseCompileToolbar::NiagaraToolBarExtenderHandle;
const FName FVerseCompileToolbar::MaterialMenuOwnerName = TEXT("VerseCompileToolbar");

namespace VerseCompileToolbar_Private
{
	static FText GetButtonLabel()
	{
		return LOCTEXT("CompileVerse", "Compile Verse");
	}

	static FText GetButtonTooltip()
	{
		return LOCTEXT("CompileVerseTooltip", "Compile all Verse code in the project, rebuilding reflection for Verse-authored assets.");
	}

	static FSlateIcon GetButtonIcon()
	{
		return FSlateIcon(FSolarisEditorStyle::GetStyleSetName(), FSolarisEditorStyle::BuildScriptsIconStyleName);
	}
}

void FVerseCompileToolbar::Register()
{
	RegisterMaterialEditorButton();
	RegisterNiagaraSystemEditorButton();
}

void FVerseCompileToolbar::Unregister()
{
	if (UToolMenus* ToolMenus = UToolMenus::TryGet())
	{
		ToolMenus->UnregisterOwnerByName(MaterialMenuOwnerName);
	}

	if (NiagaraToolBarExtenderHandle.IsValid() && FModuleManager::Get().IsModuleLoaded("NiagaraEditor"))
	{
		FNiagaraEditorModule& NiagaraEditorModule = FModuleManager::GetModuleChecked<FNiagaraEditorModule>("NiagaraEditor");
		if (TSharedPtr<FExtensibilityManager> ExtensibilityManager = NiagaraEditorModule.GetToolBarExtensibilityManager())
		{
			ExtensibilityManager->GetExtenderDelegates().RemoveAll(
				[](const FAssetEditorExtender& Delegate)
				{
					return Delegate.GetHandle() == NiagaraToolBarExtenderHandle;
				}
			);
		}
	}
	NiagaraToolBarExtenderHandle.Reset();
}

bool FVerseCompileToolbar::CanCompileVerse()
{
	return ISolarisEditorModule::IsModuleLoaded();
}

void FVerseCompileToolbar::CompileVerse()
{
	if (ISolarisEditorModule::IsModuleLoaded())
	{
		ISolarisEditorModule::Get().BuildScripts(ISolarisEditorModule::EBuildScriptsInstigator::User);
	}
}

void FVerseCompileToolbar::RegisterMaterialEditorButton()
{
	UToolMenus* ToolMenus = UToolMenus::Get();
	if (ToolMenus == nullptr)
	{
		return;
	}

	FToolMenuOwnerScoped OwnerScoped(MaterialMenuOwnerName);

	UToolMenu* ToolBar = ToolMenus->ExtendMenu("AssetEditor.MaterialEditor.ToolBar");
	if (ToolBar == nullptr)
	{
		return;
	}

	FToolMenuSection& Section = ToolBar->FindOrAddSection("MaterialTools");
	Section.AddDynamicEntry("VerseCompile", FNewToolMenuSectionDelegate::CreateLambda([](FToolMenuSection& InSection)
	{
		if (!FVerseCompileToolbar::CanCompileVerse())
		{
			return;
		}

		InSection.AddEntry(FToolMenuEntry::InitToolBarButton(
			"CompileVerse",
			FUIAction(
				FExecuteAction::CreateStatic(&FVerseCompileToolbar::CompileVerse),
				FCanExecuteAction::CreateStatic(&FVerseCompileToolbar::CanCompileVerse)),
			VerseCompileToolbar_Private::GetButtonLabel(),
			VerseCompileToolbar_Private::GetButtonTooltip(),
			VerseCompileToolbar_Private::GetButtonIcon()));
	}));
}

void FVerseCompileToolbar::RegisterNiagaraSystemEditorButton()
{
	FNiagaraEditorModule& NiagaraEditorModule = FModuleManager::LoadModuleChecked<FNiagaraEditorModule>("NiagaraEditor");
	TSharedPtr<FExtensibilityManager> ExtensibilityManager = NiagaraEditorModule.GetToolBarExtensibilityManager();
	if (!ExtensibilityManager.IsValid())
	{
		return;
	}

	const int32 NewIndex = ExtensibilityManager->GetExtenderDelegates().Add(FAssetEditorExtender::CreateStatic(&FVerseCompileToolbar::GetNiagaraSystemToolbarExtender));
	NiagaraToolBarExtenderHandle = ExtensibilityManager->GetExtenderDelegates()[NewIndex].GetHandle();
}

TSharedRef<FExtender> FVerseCompileToolbar::GetNiagaraSystemToolbarExtender(const TSharedRef<FUICommandList> CommandList, const TArray<UObject*> EditingObjects)
{
	TSharedRef<FExtender> Extender = MakeShared<FExtender>();

	const bool bIsNiagaraSystem = EditingObjects.ContainsByPredicate([](const UObject* EditingObject)
	{
		return EditingObject != nullptr && EditingObject->IsA<UNiagaraSystem>();
	});

	if (bIsNiagaraSystem && CanCompileVerse())
	{
		Extender->AddToolBarExtension(
			"Compile",
			EExtensionHook::After,
			CommandList,
			FToolBarExtensionDelegate::CreateStatic(&FVerseCompileToolbar::BuildNiagaraToolbarButton)
		);
	}

	return Extender;
}

void FVerseCompileToolbar::BuildNiagaraToolbarButton(FToolBarBuilder& ToolBarBuilder)
{
	ToolBarBuilder.BeginSection("Verse");
	{
		ToolBarBuilder.AddToolBarButton(
			FUIAction(
				FExecuteAction::CreateStatic(&FVerseCompileToolbar::CompileVerse),
				FCanExecuteAction::CreateStatic(&FVerseCompileToolbar::CanCompileVerse)),
			NAME_None,
			VerseCompileToolbar_Private::GetButtonLabel(),
			VerseCompileToolbar_Private::GetButtonTooltip(),
			VerseCompileToolbar_Private::GetButtonIcon()
		);
	}
	ToolBarBuilder.EndSection();
}

#undef LOCTEXT_NAMESPACE
