// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Containers/ArrayView.h"
#include "Containers/StringFwd.h"
#include "Containers/StringView.h"
#include "Templates/Function.h"
#include "UObject/NameTypes.h"

class UObject;
class UPackage;
struct FTopLevelAssetPath;

/**
 * Temporary: cooked data keeps the old path of script types that moved to another module, so a move does not change
 * every cooked package that uses the type (and does not grow the patch).
 *
 * Opt in per destination script package, or per type, in the engine ini:
 *   [CookedScriptPathAliases]
 *   +Package=/Script/RenderAssets
 *   +Type=/Script/CoreUObject.DataAsset
 * Each class, struct and enum in a listed package, and each listed type, that has a CoreRedirect from another script
 * package cooks under the redirect's old path, and the loader finds it under both paths. List single types when the
 * destination package already has types moved in earlier that cook under their new path. The old script package must still exist; saving a
 * package that uses the type is an error otherwise. Use one class, struct or enum redirect per moved type; package
 * redirects are not used.
 *
 * The list and the redirects are read from the ini of the process, the same for every target platform: put the
 * redirects in an ini loaded before the type's module, not in code or StartupModule, since lookups are cached and the
 * loader registers the aliases once. Changing the list, or the redirect of a type loaded when the cook starts,
 * invalidates every package of an incremental cook.
 *
 * To cook the real paths, remove the ini list (one patch for all the moved types). Remove this file and its callers
 * when no list is left.
 */
namespace UE::CookedScriptPathAliases
{
	/** The path a top level script object (a type or a CDO) cooks under. False if it keeps its own path. */
	COREUOBJECT_API bool FindCookedPath(FName PackageName, FName ObjectName, FName& OutPackageName, FName& OutObjectName);

	/** The path a script type reads as in cooked data and in cook metadata. Path itself if it has no alias. */
	COREUOBJECT_API FTopLevelAssetPath GetCookedPath(const FTopLevelAssetPath& Path);

	/** The package Object cooks under and its cooked name, if Object is a top level script object with an alias. */
	COREUOBJECT_API UPackage* FindCookedOuter(const UObject* Object, FName& OutObjectName);

	/** GetFullName() of Object as it reads in cooked data. */
	COREUOBJECT_API void AppendCookedFullName(const UObject* Object, FStringBuilderBase& Out);

	/** Calls Callback with the cooked path of a top level script object and of each of its public subobjects. Does nothing if it has no alias. */
	COREUOBJECT_API void ForEachCookedPath(UObject* Object, TFunctionRef<void(FStringView CookedPath, UObject* PathObject)> Callback);

	/** The script packages with moved types that cook under their old path: the listed packages and those of the listed types. */
	COREUOBJECT_API TConstArrayView<FName> GetAliasedPackages();

#if WITH_EDITOR
	/**
	 * The listed packages and types, and the old path of each loaded type with an alias, empty without a list. The cooker
	 * stores a hash of it with its settings, so that changing the list or the redirects invalidates the cook.
	 */
	COREUOBJECT_API FString GetAliasesString();

	/** Reads the ini list again on next use, and forgets the cached paths. Views from GetAliasedPackages are invalidated. */
	COREUOBJECT_API void ResetForTest();
#endif
}
