// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "HAL/Platform.h"
#include "Containers/Array.h"
#include "UObject/NameTypes.h"
#include "Templates/SubclassOf.h"

#if WITH_EDITOR

class UActorComponent;
class UBlueprint;
class UBlueprintGeneratedClass;
class UClass;
class UObject;
class USCS_Node;
enum EBlueprintType : int;

/**
 * Editor-side Blueprint create/skeleton operations callable from the runtime Engine module.
 *
 * The option enums (EBlueprintCompileOptions, EAddComponentToBPHarvestMode) are type-erased to
 * int32. CompileBlueprint takes no FCompilerResultsLog* (Engine never passes one).
 */
class IEditorKismetUtilsProvider
{
public:
	virtual ~IEditorKismetUtilsProvider() = default;

	/** FKismetEditorUtilities::CreateBlueprint (BlueprintClassType / BlueprintGeneratedClassType overload). */
	virtual UBlueprint* CreateBlueprint(UClass* ParentClass, UObject* Outer, const FName NewBPName, EBlueprintType BlueprintType, TSubclassOf<UBlueprint> BlueprintClassType, TSubclassOf<UBlueprintGeneratedClass> BlueprintGeneratedClassType, FName CallingContext = NAME_None) = 0;

	/** FKismetEditorUtilities::GenerateBlueprintSkeleton. */
	virtual bool GenerateBlueprintSkeleton(UBlueprint* BlueprintObj, bool bForceRegeneration = false) = 0;

	/** Broadcasts FKismetEditorUtilities::OnBlueprintUnloaded. */
	virtual void BroadcastBlueprintUnloaded(UBlueprint* BP) = 0;

	/** Broadcasts FKismetEditorUtilities::OnBlueprintGeneratedClassUnloaded. */
	virtual void BroadcastBlueprintGeneratedClassUnloaded(UBlueprintGeneratedClass* BPGC) = 0;

	/** FKismetEditorUtilities::CompileBlueprint. CompileOptions is an EBlueprintCompileOptions bitmask. */
	virtual void CompileBlueprint(UBlueprint* BP, int32 CompileOptions) = 0;

	/** FKismetEditorUtilities::AddComponentsToBlueprint. HarvestMode is an EAddComponentToBPHarvestMode value. */
	virtual void AddComponentsToBlueprint(UBlueprint* BP, const TArray<UActorComponent*>& Components, int32 HarvestMode, bool bKeepMobility, USCS_Node* OptionalNewRootNode = nullptr, TArray<USCS_Node*>* OutNodes = nullptr) = 0;
};

extern ENGINE_API IEditorKismetUtilsProvider* GEditorKismetUtilsProvider;

#endif // WITH_EDITOR
