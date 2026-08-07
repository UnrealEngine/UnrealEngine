// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"
#include "Containers/Array.h"
#include "Containers/Map.h"
#include "Containers/Set.h"
#include "Containers/UnrealString.h"
#include "IModularTestResolver.h"
#include "Templates/Function.h"
#include "Templates/SharedPointer.h"

#ifndef MODULARTESTFRAMEWORK_API
#define MODULARTESTFRAMEWORK_API
#endif

namespace UE::MTF
{
	MODULARTESTFRAMEWORK_API void TopoSortPlugins(
		TArray<FString>& InOutNames,
		const TSet<FString>& AllowedSet,
		TMap<FString, TSet<FString>>* OutFullDeps = nullptr);

	MODULARTESTFRAMEWORK_API void MountExplicitlyLoadedDependencies(
		const FString& RootPluginName,
		const TCHAR* InLogContextPrefix = TEXT("[ModularTestRunner]"));

	// False if a required non-ExplicitlyLoaded dependency is not enabled here (mounting would raise a plugin-load
	// error, fatal under -unattended). OutMissingDependency names that dependency; empty means PluginName is absent.
	MODULARTESTFRAMEWORK_API bool AreRequiredPluginsEnabled(
		const FString& PluginName,
		FString* OutMissingDependency = nullptr);

	// False if a module the loader would attempt for PluginName is not present in this binary (never built for
	// this target, or BuildId-stale). OutMissingModule names that module; empty means PluginName is absent.
	MODULARTESTFRAMEWORK_API bool AreRequiredModulesAvailable(
		const FString& PluginName,
		FString* OutMissingModule = nullptr);

	// Resolvers record why they intentionally skipped a companion, keyed by the caller's unresolved ref, so the
	// runner classifies not-resolved companions from data instead of re-deriving from a ref it cannot interpret.
	MODULARTESTFRAMEWORK_API void ResetCompanionSkipReasons();
	MODULARTESTFRAMEWORK_API void RecordCompanionSkipReason(const FString& UnresolvedRef, const FString& Reason);
	MODULARTESTFRAMEWORK_API bool FindCompanionSkipReason(const FString& UnresolvedRef, FString& OutReason);
	MODULARTESTFRAMEWORK_API TMap<FString, FString> GetCompanionSkipReasons();

	MODULARTESTFRAMEWORK_API void MountTestCompanions(
		const TArray<FModularTestUnresolvedPluginRef>& CompanionNames,
		TFunction<void(TMap<FModularTestUnresolvedPluginRef, TSharedRef<IModularTestResolvedPluginHandle>>)> OnComplete,
		TFunction<bool()> IsCancelled = {},
		const TCHAR* InLogContextPrefix = TEXT("[ModularTestRunner.Worker]"));

	MODULARTESTFRAMEWORK_API void UnmountTestCompanions(
		const TArray<TSharedRef<IModularTestResolvedPluginHandle>>& PluginsToUnload,
		TFunction<void(TArray<FString>, TArray<FModularTestUnloadPluginResult>)> OnComplete,
		TFunction<bool()> IsCancelled = {},
		const TCHAR* InLogContextPrefix = TEXT("[ModularTestRunner.Worker]"));
}
