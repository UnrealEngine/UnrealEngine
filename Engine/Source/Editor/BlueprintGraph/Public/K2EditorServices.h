// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Templates/SharedPointerFwd.h"

class IAssetEditorInstance;
class IBlueprintEditor;
class IK2BlueprintEditorContext;
class IToolkit;
struct FEdGraphSchemaAction;

/**
 * Kismet-implemented services giving BlueprintGraph access to the Blueprint editor without a
 * BlueprintGraph->Kismet link dependency. Kismet binds the implementation at static-init via a
 * self-registering registrar (never unregistered). Unlike the always-bound provider seams,
 * GetK2EditorServices returns null until Kismet loads (-game/commandlet Blueprint compiles load
 * KismetCompiler+BlueprintGraph without Kismet); each call site's null path mirrors the
 * corresponding Kismet-absent legacy behavior, as documented per method.
 */
class IK2EditorServices
{
public:
	/**
	 * FBlueprintCompilationManager::IsGeneratedClassLayoutReady. The null-services path matches
	 * the manager-absent legacy path (true: always assume generated class layout is good).
	 */
	virtual bool IsGeneratedClassLayoutReady() const = 0;

	/**
	 * FBlueprintNamespaceHelper::RefreshEditorFeatureConsoleFlags. The null-services path is a
	 * no-op: the console flags it syncs are registered by Kismet, so they do not exist before
	 * Kismet loads (Kismet re-syncs once in its StartupModule).
	 */
	virtual void RefreshEditorFeatureConsoleFlags() const = 0;

	/**
	 * FBlueprintNamespaceUtilities::RefreshBlueprintEditorFeatures. The null-services path is a
	 * no-op: with Kismet absent there are no Blueprint editors to refresh.
	 */
	virtual void RefreshBlueprintEditorFeatures() const = 0;

	/**
	 * Closes all open Blueprint editors for an editor refresh (FBlueprintEditorModule::
	 * GetBlueprintEditors + CloseWindow). The null-services path is a no-op: with Kismet absent
	 * there are no Blueprint editors to close.
	 */
	virtual void CloseBlueprintEditorsForRefresh() const = 0;

	/**
	 * UBlueprintPaletteFavorites::Get()->IsFavorited. The null-services path returns false,
	 * matching the legacy favorites-unavailable path (UBlueprintPaletteFavorites::Get()
	 * returning null).
	 */
	virtual bool IsFavoritedBlueprintPaletteAction(const FEdGraphSchemaAction& PaletteAction) const = 0;

	/**
	 * StaticCastSharedPtr<IBlueprintEditor> on a toolkit already verified to be a Blueprint
	 * editor (IToolkit::IsBlueprintEditor); such a toolkit only exists once Kismet is loaded.
	 * Kismet-owned IBlueprintEditor appears here by forward declaration only, to keep
	 * FKismetEditorUtilities::GetIBlueprintEditorForObject's public signature intact.
	 */
	virtual TSharedPtr<IBlueprintEditor> GetBlueprintEditorForToolkit(const TSharedPtr<IToolkit>& Toolkit) const = 0;

	/** As above, but returning the BlueprintGraph-facing editor abstraction. */
	virtual TSharedPtr<IK2BlueprintEditorContext> GetBlueprintEditorContextForToolkit(const TSharedPtr<IToolkit>& Toolkit) const = 0;

	/**
	 * static_cast<FBlueprintEditor*> on an IAssetEditorInstance known to edit a Blueprint asset
	 * (null passes through null, preserving the legacy null-editor path).
	 */
	virtual IK2BlueprintEditorContext* GetBlueprintEditorContextForAssetEditor(IAssetEditorInstance* AssetEditor) const = 0;

protected:
	~IK2EditorServices() = default;
};

BLUEPRINTGRAPH_API void SetK2EditorServices(const IK2EditorServices* Services);

/** Null until Kismet loads; callers branch on it, preserving the legacy behaviors above. */
BLUEPRINTGRAPH_API const IK2EditorServices* GetK2EditorServices();
