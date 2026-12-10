// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "VerseAssetCompileToolbar.h"

#include "AssetRegistry/AssetData.h"
#include "Editor.h"
#include "ISolarisEditorModule.h"
#include "ISolarisModule.h"
#include "Hash/xxhash.h"
#include "Materials/MaterialInterface.h"
#include "Misc/CoreDelegates.h"
#include "NiagaraEditorModule.h"
#include "NiagaraSystem.h"
#include "SolarisEditorStyle.h"
#include "Subsystems/AssetEditorSubsystem.h"
#include "ToolMenus.h"
#include "VerseEditorSettings.h"

#include "Framework/Commands/InputBindingManager.h"
#include "Framework/Commands/UIAction.h"
#include "Framework/Commands/UICommandList.h"
#include "Framework/MultiBox/MultiBoxBuilder.h"
#include "Framework/MultiBox/MultiBoxExtender.h"
#include "Modules/ModuleManager.h"
#include "Textures/SlateIcon.h"
#include "Toolkits/AssetEditorToolkit.h"

#define LOCTEXT_NAMESPACE "VerseCompileToolbar"

FDelegateHandle FVerseCompileToolbar::NiagaraToolBarExtenderHandle;
FDelegateHandle FVerseCompileToolbar::PostEngineInitHandle;
FDelegateHandle FVerseCompileToolbar::AssetOpenedHandle;
FDelegateHandle FVerseCompileToolbar::AssetClosedHandle;
FDelegateHandle FVerseCompileToolbar::SaveExtenderHandle;
TMap<TWeakObjectPtr<UObject>, uint64> FVerseCompileToolbar::OpenAssetMetadata;
TMap<TWeakPtr<FUICommandList>, FUIAction> FVerseCompileToolbar::HookedLists;
const FName FVerseCompileToolbar::MaterialMenuOwnerName = TEXT("VerseCompileToolbar");

namespace VerseCompileToolbar_Private
{
	static bool IsTrackedAsset(const UObject* Asset)
	{
		return Asset != nullptr
			&& !Asset->HasAnyFlags(RF_Transient)
			&& Asset->GetPackage() != GetTransientPackage()
			&& (Asset->IsA<UNiagaraSystem>() || Asset->IsA<UMaterialInterface>());
	}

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

	if (!UVerseEditorSettings::ShouldCompileVerseOnAssetEditorSave())
	{
		return;
	}

	// Seed the baseline manifest hash when a tracked asset's editor opens, so a save with no Verse change is a no-op.
	// At Default loading phase GEditor is not created yet; defer until the editor subsystem exists.
	if (GEditor)
	{
		BindAssetEditorDelegates();
	}
	else
	{
		PostEngineInitHandle = FCoreDelegates::GetOnPostEngineInit().AddStatic(&FVerseCompileToolbar::BindAssetEditorDelegates);
	}

	// Wrap each asset editor's Save command so we compile on (and only on) an in-editor save.
	if (TSharedPtr<FExtensibilityManager> SharedToolBarManager = FAssetEditorToolkit::GetSharedToolBarExtensibilityManager())
	{
		TArray<FAssetEditorExtender>& Extenders = SharedToolBarManager->GetExtenderDelegates();
		const int32 NewIndex = Extenders.Add(FAssetEditorExtender::CreateStatic(&FVerseCompileToolbar::ExtendToolbar));
		SaveExtenderHandle = Extenders[NewIndex].GetHandle();
	}
}

void FVerseCompileToolbar::BindAssetEditorDelegates()
{
	if (UAssetEditorSubsystem* AssetEditorSubsystem = GEditor ? GEditor->GetEditorSubsystem<UAssetEditorSubsystem>() : nullptr)
	{
		AssetOpenedHandle = AssetEditorSubsystem->OnAssetOpenedInEditor().AddStatic(&FVerseCompileToolbar::OnAssetEditorOpened);
		AssetClosedHandle = AssetEditorSubsystem->OnAssetClosedInEditor().AddStatic(&FVerseCompileToolbar::OnAssetEditorClosed);
	}
}

void FVerseCompileToolbar::Unregister()
{
	FCoreDelegates::GetOnPostEngineInit().Remove(PostEngineInitHandle);
	PostEngineInitHandle.Reset();

	if (GEditor)
	{
		if (UAssetEditorSubsystem* AssetEditorSubsystem = GEditor->GetEditorSubsystem<UAssetEditorSubsystem>())
		{
			AssetEditorSubsystem->OnAssetOpenedInEditor().Remove(AssetOpenedHandle);
			AssetEditorSubsystem->OnAssetClosedInEditor().Remove(AssetClosedHandle);
		}
	}
	AssetOpenedHandle.Reset();
	AssetClosedHandle.Reset();
	OpenAssetMetadata.Empty();

	if (SaveExtenderHandle.IsValid())
	{
		if (TSharedPtr<FExtensibilityManager> SharedToolBarManager = FAssetEditorToolkit::GetSharedToolBarExtensibilityManager())
		{
			SharedToolBarManager->GetExtenderDelegates().RemoveAll(
				[](const FAssetEditorExtender& Delegate)
				{
					return Delegate.GetHandle() == SaveExtenderHandle;
				});
		}
	}
	SaveExtenderHandle.Reset();

	// Restore the original Save action on any still-open editor before we let go, so no wrapper dangles after unload.
	if (const TSharedPtr<const FUICommandInfo> SaveCommand = FInputBindingManager::Get().FindCommandInContext(TEXT("AssetEditor"), TEXT("SaveAsset")))
	{
		for (const TPair<TWeakPtr<FUICommandList>, FUIAction>& Hooked : HookedLists)
		{
			if (const TSharedPtr<FUICommandList> List = Hooked.Key.Pin())
			{
				List->MapAction(SaveCommand, Hooked.Value);
			}
		}
	}
	HookedLists.Empty();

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

bool FVerseCompileToolbar::ShouldShowCompileButton()
{
	// The manual button is redundant while compiling on save, so hide it when that setting is enabled.
	return CanCompileVerse() && !UVerseEditorSettings::ShouldCompileVerseOnAssetEditorSave();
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
		if (!FVerseCompileToolbar::ShouldShowCompileButton())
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

	if (bIsNiagaraSystem && ShouldShowCompileButton())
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

uint64 FVerseCompileToolbar::ComputeManifestHash(UObject* Asset)
{
#if WITH_VERSE_COMPILER
	if (Asset && ISolarisModule::IsAvailable())
	{
		const FAssetData AssetData(Asset);
		if (const TOptional<ISolarisModule::FAssetManifestResult> Result = ISolarisModule::Get().GenerateAssetManifest(AssetData))
		{
			const uLang::CUTF8String& ManifestText = Result->Manifest;
			return FXxHash64::HashBuffer(ManifestText.AsCString(), ManifestText.ByteLen()).Hash;
		}
	}
#endif
	return 0;
}

TSharedRef<FExtender> FVerseCompileToolbar::ExtendToolbar(const TSharedRef<FUICommandList> CommandList, const TArray<UObject*> EditingObjects)
{
	// Prune dead command lists so the guard stays bounded to currently-open editors.
	for (auto It = HookedLists.CreateIterator(); It; ++It)
	{
		if (!It->Key.IsValid()) { It.RemoveCurrent(); }
	}

	const TWeakPtr<FUICommandList> WeakCommandList = CommandList;
	if (EditingObjects.ContainsByPredicate(&VerseCompileToolbar_Private::IsTrackedAsset) && !HookedLists.Contains(WeakCommandList))
	{
		const TSharedPtr<const FUICommandInfo> SaveCommand = FInputBindingManager::Get().FindCommandInContext(TEXT("AssetEditor"), TEXT("SaveAsset"));
		if (const FUIAction* ExistingAction = SaveCommand.IsValid() ? CommandList->GetActionForCommand(SaveCommand) : nullptr)
		{
			HookedLists.Add(WeakCommandList, *ExistingAction);

			// Chain the editor's real Save, then run compile check.
			FUIAction WrappedAction = *ExistingAction;
			const FExecuteAction OriginalExecute = WrappedAction.ExecuteAction;
			const TArray<UObject*> SavedAssets = EditingObjects;
			WrappedAction.ExecuteAction = FExecuteAction::CreateLambda([OriginalExecute, SavedAssets]()
			{
				OriginalExecute.ExecuteIfBound();
				FVerseCompileToolbar::OnEditorSaved(SavedAssets);
			});
			CommandList->MapAction(SaveCommand, WrappedAction);
		}
	}

	return MakeShared<FExtender>();
}

void FVerseCompileToolbar::OnEditorSaved(TArray<UObject*> SavedAssets)
{
	bool bChanged = false;
	for (UObject* Asset : SavedAssets)
	{
		if (!VerseCompileToolbar_Private::IsTrackedAsset(Asset))
		{
			continue;
		}

		const uint64* PrevHash = OpenAssetMetadata.Find(Asset);
		const uint64 NewHash = ComputeManifestHash(Asset);
		bChanged |= (PrevHash == nullptr || *PrevHash != NewHash);
		OpenAssetMetadata.Add(Asset, NewHash);
	}

	if (bChanged && UVerseEditorSettings::ShouldCompileVerseOnAssetEditorSave() && ISolarisEditorModule::IsModuleLoaded())
	{
		// UserAssetEditorSave behaves as a user-initiated build but skips the all dirty-asset save prompt.
		ISolarisEditorModule::Get().BuildScripts(ISolarisEditorModule::EBuildScriptsInstigator::UserAssetEditorSave);
	}
}

void FVerseCompileToolbar::OnAssetEditorOpened(UObject* Asset, IAssetEditorInstance* EditorInstance)
{
	if (!VerseCompileToolbar_Private::IsTrackedAsset(Asset))
	{
		return;
	}

	OpenAssetMetadata.Add(Asset, ComputeManifestHash(Asset));
}

void FVerseCompileToolbar::OnAssetEditorClosed(UObject* Asset, IAssetEditorInstance* EditorInstance)
{
	if (!VerseCompileToolbar_Private::IsTrackedAsset(Asset))
	{
		return;
	}

	OpenAssetMetadata.Remove(Asset);
}

#undef LOCTEXT_NAMESPACE
