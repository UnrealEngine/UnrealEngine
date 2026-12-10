// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "CoreMinimal.h"
#include "Delegates/IDelegateInstance.h"
#include "Framework/Commands/UIAction.h"

class FExtender;
class FToolBarBuilder;
class FUICommandList;
class IAssetEditorInstance;

class FVerseCompileToolbar
{
public:
	static void Register();
	static void Unregister();

	static void CompileVerse();
	static bool CanCompileVerse();
	static bool ShouldShowCompileButton();

private:
	static void RegisterMaterialEditorButton();
	static void RegisterNiagaraSystemEditorButton();

	static TSharedRef<FExtender> GetNiagaraSystemToolbarExtender(const TSharedRef<FUICommandList> CommandList, const TArray<UObject*> EditingObjects);
	static void BuildNiagaraToolbarButton(FToolBarBuilder& ToolBarBuilder);

	static void BindAssetEditorDelegates();
	static void OnAssetEditorOpened(UObject* Asset, IAssetEditorInstance* EditorInstance);
	static void OnAssetEditorClosed(UObject* Asset, IAssetEditorInstance* EditorInstance);

	static uint64 ComputeManifestHash(UObject* Asset);

	static TSharedRef<FExtender> ExtendToolbar(const TSharedRef<FUICommandList> CommandList, const TArray<UObject*> EditingObjects);
	static void OnEditorSaved(TArray<UObject*> SavedAssets);

	static FDelegateHandle NiagaraToolBarExtenderHandle;

	static FDelegateHandle PostEngineInitHandle;
	static FDelegateHandle AssetOpenedHandle;
	static FDelegateHandle AssetClosedHandle;
	static FDelegateHandle SaveExtenderHandle;
	static TMap<TWeakObjectPtr<UObject>, uint64> OpenAssetMetadata;
	static TMap<TWeakPtr<FUICommandList>, FUIAction> HookedLists;

	static const FName MaterialMenuOwnerName;
};
