// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "IDocumentationBridge.h"

#include "ContentBrowserModule.h"
#include "Dialogs/Dialogs.h"
#include "Editor.h"
#include "Editor/EditorPerProjectUserSettings.h"
#include "IContentBrowserSingleton.h"
#include "Modules/ModuleManager.h"
#include "Subsystems/AssetEditorSubsystem.h"
#include "UObject/UObjectGlobals.h"

class FDocumentationBridge : public IDocumentationBridge
{
public:
	virtual bool IsDisplayingDocumentationLinks() const override
	{
		return GetDefault<UEditorPerProjectUserSettings>()->bDisplayDocumentationLink;
	}

	virtual void OpenEditorForAsset(UObject* Asset) const override
	{
		if (GEditor && Asset)
		{
			GEditor->GetEditorSubsystem<UAssetEditorSubsystem>()->OpenEditorForAsset(Asset);
		}
	}

	virtual void SyncBrowserToAssets(const TArray<UObject*>& Assets) const override
	{
		FContentBrowserModule& ContentBrowserModule = FModuleManager::Get().LoadModuleChecked<FContentBrowserModule>("ContentBrowser");
		ContentBrowserModule.Get().SyncBrowserToAssets(Assets);
	}

	virtual bool ConfirmOpenExternalUrl(const FText& Message, const FText& Title) const override
	{
		FSuppressableWarningDialog::FSetupInfo Info(Message, Title, TEXT("SuppressOpenURLWarning"));
		Info.ConfirmText = NSLOCTEXT("Documentation", "OpenURL_yes", "Yes");
		Info.CancelText = NSLOCTEXT("Documentation", "OpenURL_no", "No");
		FSuppressableWarningDialog OpenURLWarning(Info);
		return OpenURLWarning.ShowModal() != FSuppressableWarningDialog::Cancel;
	}
};

namespace UnrealEdDocumentationBridge
{
	FDocumentationBridge GDocumentationBridge;

	void Register()
	{
		IDocumentationBridge::Set(&GDocumentationBridge);
	}

	void Unregister()
	{
		IDocumentationBridge::Set(nullptr);
	}
}
