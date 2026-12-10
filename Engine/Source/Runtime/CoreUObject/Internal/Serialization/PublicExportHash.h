// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Containers/ArrayView.h"
#include "Containers/StringFwd.h"
#include "Containers/StringView.h"
#include "CoreTypes.h"
#include "UObject/NameTypes.h"
#include "UObject/ObjectResource.h"

class UObject;

/**
 * The public export hash identifies an export in the package that holds it: importers store it, the loader looks it up.
 * It is the hash of the object's key: '/' then the lower-cased name of each object from the package that holds it down to
 * the object, e.g. "/map/persistentlevel/actor".
 * An object stored in another package than its outer has no path in the package that holds it, and its name alone is not
 * unique there: its key starts with the outermost package name followed by ':' and the outer chain down to the object,
 * e.g. "/game/map:map/parent/child" (disjoint from local keys, since ':' cannot appear in UObject names).
 * Every producer of the hash goes through here. The key is part of the cooked data: changing it needs a
 * CookIncrementalVersion bump.
 */
namespace UE::PublicExportHash
{

/**
 * Appends the key of an import or export of the tables of a package, which is PackageName.
 * Appends nothing for a package, which has no key.
 */
COREUOBJECT_API void AppendKey(TConstArrayView<FObjectImport> Imports, TConstArrayView<FObjectExport> Exports, FName PackageName, FPackageIndex Index, FStringBuilderBase& OutKey);

/** Appends the key of an object in memory, the one of its import and export table entries. Appends nothing for a package. */
COREUOBJECT_API void AppendKey(const UObject* Object, FStringBuilderBase& OutKey);

/** The hash of a key that is not empty */
COREUOBJECT_API uint64 GetHash(FStringView Key);

} // namespace UE::PublicExportHash
