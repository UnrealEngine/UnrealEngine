// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "CoreTypes.h"

class FPackageObjectIndex;
class UObject;

/**
 * Returns the script object with the given script import index, as found by the active package loader, or nullptr
 * if the loader does not know of one. Thread-safe, but callers on threads other than the game thread must prevent
 * garbage collection (for example with FGCScopeGuard) while they use the returned object.
 */
COREUOBJECT_API UObject* FindScriptImportObject(const FPackageObjectIndex& ScriptImportIndex);
