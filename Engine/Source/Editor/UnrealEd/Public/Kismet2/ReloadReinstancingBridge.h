// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Containers/Map.h"
#include "Containers/Set.h"
#include "Templates/Function.h"

class UBlueprint;
class UClass;
class UEnum;
class UK2Node;
class UObject;
class UScriptStruct;
enum class EBlueprintCompileOptions;

/**
 * Bridge into the BlueprintGraph module for the blueprint reinstancing pieces the reload
 * (hot-reload / live coding) orchestration in UnrealEd uses, so the UnrealEd->BlueprintGraph
 * link dependency can later be removed. Implemented and bound by the BlueprintGraph module
 * via a self-registering static on module load.
 */
class IReloadReinstancingBridge
{
public:
	virtual ~IReloadReinstancingBridge() = default;

	/**
	 * Re-instances a class after reload (FReloadClassReinstancer). NewClass is null when the
	 * class itself did not change and only its CDO needs reconstructing. Blueprints recompiled
	 * during reinstancing are added to CompiledBlueprints.
	 */
	virtual void ReinstanceClassAfterReload(UClass* NewClass, UClass* OldClass, UObject* OldClassCDO, const TSet<UObject*>& ReinstancingObjects, TSet<UBlueprint*>& CompiledBlueprints) = 0;

	/** FBlueprintEditorUtils::UpdateScriptStructsInNodes(ChangedStructs, OnNodeFoundOrUpdated). */
	virtual void UpdateScriptStructsInNodes(const TMap<UScriptStruct*, UScriptStruct*>& ChangedStructs, TFunction<void(UBlueprint*, UK2Node*)> OnNodeFoundOrUpdated) = 0;

	/** FBlueprintEditorUtils::UpdateEnumsInNodes(ChangedEnums, OnNodeFoundOrUpdated). */
	virtual void UpdateEnumsInNodes(const TMap<UEnum*, UEnum*>& ChangedEnums, TFunction<void(UBlueprint*, UK2Node*)> OnNodeFoundOrUpdated) = 0;

	/** FKismetEditorUtilities::CompileBlueprint(Blueprint, Options). */
	virtual void CompileBlueprint(UBlueprint* Blueprint, EBlueprintCompileOptions Options) = 0;
};

UNREALED_API void SetReloadReinstancingBridge(IReloadReinstancingBridge* InBridge);

/** Returns the bridge bound by the BlueprintGraph module; BlueprintGraph is resident whenever UnrealEd is (FUnrealEdModule::StartupModule loads Kismet, which links BlueprintGraph). */
UNREALED_API IReloadReinstancingBridge* GetReloadReinstancingBridge();
