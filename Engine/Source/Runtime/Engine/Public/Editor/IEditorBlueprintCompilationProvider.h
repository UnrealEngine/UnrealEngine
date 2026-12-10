// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "HAL/Platform.h"
#include "Containers/UnrealString.h"

#if WITH_EDITOR

class UBlueprint;
struct FUObjectSerializeContext;
namespace UE::Cook { class FCookDependency; }

/**
 * Editor-side bridge to the Kismet-module statics the runtime Engine module needs:
 * FBlueprintCompilationManager and FFindInBlueprintSearchManager.
 */
class IEditorBlueprintCompilationProvider
{
public:
	virtual ~IEditorBlueprintCompilationProvider() = default;

	/** FBlueprintCompilationManager::NotifyBlueprintLoaded(Blueprint). */
	virtual void NotifyBlueprintLoaded(UBlueprint* Blueprint) = 0;

	/** FBlueprintCompilationManager::FlushCompilationQueue(InLoadContext). */
	virtual void FlushCompilationQueue(FUObjectSerializeContext* InLoadContext) = 0;

	/**
	 * FFindInBlueprintSearchManager::Get().AddOrUpdateBlueprintSearchMetadata. The
	 * EAddOrUpdateBlueprintSearchMetadataFlags / EFiBVersion arguments are passed as bools that the
	 * impl maps onto the Kismet enums (bForceRecache -> ForceRecache, bClearCachedValue ->
	 * ClearCachedValue, bForceOldVersion -> FIB_VER_BASE override).
	 */
	virtual void AddOrUpdateBlueprintSearchMetadata(UBlueprint* Blueprint, bool bForceRecache, bool bClearCachedValue, bool bForceOldVersion) = 0;

	/** FFindInBlueprintSearchManager::Get().QuerySingleBlueprint(...).Value (empty when the result is invalid). */
	virtual FString QueryBlueprintFindInBlueprintValue(UBlueprint* Blueprint, bool bRebuildSearchData) = 0;

	/** Live UE::Private::bRunArchetypePostLoadEarly (Kismet BP.bRunArchetypePostLoadEarly cvar). */
	virtual bool IsRunArchetypePostLoadEarly() const = 0;

	/** UE::Private::BlueprintDependencies::RecordCookDependencies(Blueprint). */
	virtual UE::Cook::FCookDependency RecordBlueprintCookDependencies(const UBlueprint* Blueprint) const = 0;
};

extern ENGINE_API IEditorBlueprintCompilationProvider* GEditorBlueprintCompilationProvider;

#endif // WITH_EDITOR
