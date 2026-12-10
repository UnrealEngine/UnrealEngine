// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "PropertyEditorToolkitModule.h"
#include "PropertyEditorToolkit.h"
#include "PropertyEditorModule.h"
#include "Modules/ModuleManager.h"
#include "Toolkits/AssetEditorToolkit.h"
#include "Toolkits/IToolkit.h"

namespace PropertyEditorToolkitUtils
{
	TSharedRef<FAssetEditorToolkit> CreatePropertyEditorToolkit(const TSharedPtr<IToolkitHost>& InitToolkitHost, UObject* ObjectToEdit)
	{
		return FPropertyEditorToolkit::CreateEditor(EToolkitMode::Standalone, InitToolkitHost, ObjectToEdit);
	}

	TSharedRef<FAssetEditorToolkit> CreatePropertyEditorToolkit(const TSharedPtr<IToolkitHost>& InitToolkitHost, const TArray<UObject*>& ObjectsToEdit)
	{
		return FPropertyEditorToolkit::CreateEditor(EToolkitMode::Standalone, InitToolkitHost, ObjectsToEdit);
	}

	TSharedRef<FAssetEditorToolkit> CreatePropertyEditorToolkit(const TSharedPtr<IToolkitHost>& InitToolkitHost, const TArray<TWeakObjectPtr<UObject>>& ObjectsToEdit)
	{
		TArray<UObject*> RawObjectsToEdit;
		for (const TWeakObjectPtr<UObject>& Object : ObjectsToEdit)
		{
			RawObjectsToEdit.Add(Object.Get());
		}
		return FPropertyEditorToolkit::CreateEditor(EToolkitMode::Standalone, InitToolkitHost, RawObjectsToEdit);
	}

	/** Void adapter bound to PropertyEditor's open-matrix delegate (the details-view "Open in Property Matrix" action). */
	static void OpenPropertyEditorToolkit(const TSharedPtr<IToolkitHost>& InitToolkitHost, const TArray<UObject*>& ObjectsToEdit)
	{
		FPropertyEditorToolkit::CreateEditor(EToolkitMode::Standalone, InitToolkitHost, ObjectsToEdit);
	}
}

/**
 * Hosts the Property Matrix asset editor. Binds PropertyEditor's open-matrix delegate so the details view's
 * "Open in Property Matrix" action can launch the toolkit without PropertyEditor depending on this module.
 */
class FPropertyEditorToolkitModule : public IModuleInterface
{
public:
	virtual void StartupModule() override
	{
		FPropertyEditorModule& PropertyEditorModule = FModuleManager::LoadModuleChecked<FPropertyEditorModule>("PropertyEditor");
		PropertyEditorModule.OnOpenPropertyEditorToolkit().BindStatic(&PropertyEditorToolkitUtils::OpenPropertyEditorToolkit);
	}

	virtual void ShutdownModule() override
	{
		if (FPropertyEditorModule* PropertyEditorModule = FModuleManager::GetModulePtr<FPropertyEditorModule>("PropertyEditor"))
		{
			PropertyEditorModule->OnOpenPropertyEditorToolkit().Unbind();
		}
	}
};

IMPLEMENT_MODULE(FPropertyEditorToolkitModule, PropertyEditorToolkit);
