// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Containers/ArrayView.h"
#include "Containers/Map.h"
#include "Containers/UnrealString.h"
#include "Templates/Function.h"
#include "Templates/SharedPointer.h"

struct FCategorizedGraphActionListBuilder;
class FCompilerResultsLog;
class IAssetEditorInstance;
class UBlueprint;
class UClass;
class UK2Node;
class UObject;
class UUserDefinedStruct;
enum class EBlueprintCompileOptions;
enum class ETreeDiffResult;
struct FBlueprintActionContext;
struct FEdGraphSchemaAction;
struct FFrame;
struct FPropertySoftPath;

/**
 * Bridge into the Kismet (blueprint editor) module for the pieces of it UnrealEd links against,
 * so the UnrealEd->Kismet link dependency can later be removed. Implemented and bound by the
 * Kismet module via a self-registering static on module load.
 */
class IBlueprintEditorBridge
{
public:
	virtual ~IBlueprintEditorBridge() = default;

	/** FBlueprintCompilationManager::CompileSynchronously(FBPCompileRequest(Blueprint, Options, Results)). */
	virtual void CompileSynchronously(UBlueprint* Blueprint, EBlueprintCompileOptions Options, FCompilerResultsLog* Results) = 0;

	/** FBlueprintCompilationManager::ReparentHierarchies(OldClassToNewClass). */
	virtual void ReparentHierarchies(const TMap<UClass*, UClass*>& OldClassToNewClass) = 0;

	/** FBlueprintCompilationManager::ReinstanceStruct(Struct). */
	virtual void ReinstanceStruct(UUserDefinedStruct* Struct) = 0;

	/** FFindInBlueprintSearchManager::Get(): constructs the FiB manager so it observes subsequent package loads. */
	virtual void PreloadFindInBlueprintSearchManager() = 0;

	/** Focuses the global find-in-blueprints results window for use, when one exists. */
	virtual void FocusGlobalFindResults() = 0;

	/** CallStackViewer::UpdateDisplayedCallstack(ScriptStack). */
	virtual void UpdateDisplayedCallstack(TArrayView<const FFrame* const> ScriptStack) = 0;

	/**
	 * SDetailsDiff::CreateDiffWindow(RemoteAsset, LocalAsset, {}, {}, ObjectClass) with the given
	 * merge conflicts reported and OutputObject set; OnWindowClosed receives the closed window's
	 * output object.
	 */
	virtual void SpawnMergeConflictsDiffWindow(const UObject* RemoteAsset, const UObject* LocalAsset, const UClass* ObjectClass, const TMap<FString, TMap<FPropertySoftPath, ETreeDiffResult>>& Conflicts, UObject* OutputObject, TFunction<void(UObject* MergedOutput)> OnWindowClosed) = 0;

	/** FBlueprintActionMenuUtils::MakePaletteMenu into a fresh FBlueprintActionMenuBuilder, appended onto OutBuilder. */
	virtual void MakePaletteMenu(const FBlueprintActionContext& FilterContext, UClass* FilterClass, FCategorizedGraphActionListBuilder& OutBuilder) = 0;

	/** FBlueprintActionMenuUtils::ExtractNodeTemplateFromAction(PaletteAction). */
	virtual const UK2Node* ExtractNodeTemplateFromAction(const TSharedPtr<FEdGraphSchemaAction>& PaletteAction) = 0;

	/** FBlueprintEditor::UpdateNodesUnrelatedStatesAfterGraphChange() on an asset editor known to be a blueprint editor. */
	virtual void UpdateNodesUnrelatedStatesAfterGraphChange(IAssetEditorInstance* AssetEditor) = 0;

	/** Registers the blueprint editor settings detail customizations with the property editor. */
	virtual void RegisterBlueprintEditorSettingsCustomizations() = 0;
};

UNREALED_API void SetBlueprintEditorBridge(IBlueprintEditorBridge* InBridge);

/** Returns the bridge bound by the Kismet module; null when Kismet is not loaded. Never loads modules. */
UNREALED_API IBlueprintEditorBridge* GetBlueprintEditorBridge();
