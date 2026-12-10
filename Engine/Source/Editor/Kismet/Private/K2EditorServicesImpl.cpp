// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

// Kismet implementation of the BlueprintGraph-owned IK2EditorServices seam. Every method is a
// stateless forward to the real Kismet code; the implementation binds via a self-registering
// static at Kismet DLL static-init.

#include "K2EditorServices.h"

#include "BlueprintCompilationManager.h"
#include "BlueprintEditor.h"
#include "BlueprintEditorModule.h"
#include "BlueprintNamespaceHelper.h"
#include "BlueprintNamespaceUtilities.h"
#include "BlueprintPaletteFavorites.h"
#include "EdGraph/EdGraphSchema.h"
#include "Modules/ModuleManager.h"
#include "Subsystems/AssetEditorSubsystem.h"
#include "Toolkits/IToolkit.h"

namespace UE::Kismet::Private
{

class FK2EditorServicesImpl final : public IK2EditorServices
{
public:
	virtual bool IsGeneratedClassLayoutReady() const override
	{
		return FBlueprintCompilationManager::IsGeneratedClassLayoutReady();
	}

	virtual void RefreshEditorFeatureConsoleFlags() const override
	{
		FBlueprintNamespaceHelper::RefreshEditorFeatureConsoleFlags();
	}

	virtual void RefreshBlueprintEditorFeatures() const override
	{
		FBlueprintNamespaceUtilities::RefreshBlueprintEditorFeatures();
	}

	virtual void CloseBlueprintEditorsForRefresh() const override
	{
		FBlueprintEditorModule& BlueprintEditorModule = FModuleManager::LoadModuleChecked<FBlueprintEditorModule>("Kismet");
		for (const TSharedRef<IBlueprintEditor>& BlueprintEditor : BlueprintEditorModule.GetBlueprintEditors())
		{
			BlueprintEditor->CloseWindow(EAssetEditorCloseReason::EditorRefreshRequested);
		}
	}

	virtual bool IsFavoritedBlueprintPaletteAction(const FEdGraphSchemaAction& PaletteAction) const override
	{
		if (UBlueprintPaletteFavorites* BlueprintFavorites = UBlueprintPaletteFavorites::Get())
		{
			return BlueprintFavorites->IsFavorited(PaletteAction);
		}
		return false;
	}

	virtual TSharedPtr<IBlueprintEditor> GetBlueprintEditorForToolkit(const TSharedPtr<IToolkit>& Toolkit) const override
	{
		return StaticCastSharedPtr<IBlueprintEditor>(Toolkit);
	}

	virtual TSharedPtr<IK2BlueprintEditorContext> GetBlueprintEditorContextForToolkit(const TSharedPtr<IToolkit>& Toolkit) const override
	{
		return StaticCastSharedPtr<IBlueprintEditor>(Toolkit);
	}

	virtual IK2BlueprintEditorContext* GetBlueprintEditorContextForAssetEditor(IAssetEditorInstance* AssetEditor) const override
	{
		// Null passes through null, preserving the legacy null-editor path at the call sites.
		return static_cast<FBlueprintEditor*>(AssetEditor);
	}
};

static FK2EditorServicesImpl GK2EditorServicesImpl;
static struct FK2EditorServicesRegistrar
{
	FK2EditorServicesRegistrar() { SetK2EditorServices(&GK2EditorServicesImpl); }
	// Intentionally never unregistered: the impl is a stateless static forwarder, and callers
	// may run after this TU's static destructors. Nulling here would silently drop an ordinary
	// shutdown onto the Kismet-absent fallback paths.
} GK2EditorServicesRegistrar_Instance;

} // namespace UE::Kismet::Private
