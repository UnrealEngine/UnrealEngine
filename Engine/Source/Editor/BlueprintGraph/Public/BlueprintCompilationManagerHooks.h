// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Containers/ContainersFwd.h"

class FProperty;
class UClass;

/**
 * Kismet-implemented hook exposing FBlueprintCompilationManager::GetDefaultValue to the compiler
 * without a KismetCompiler->Kismet link dependency. Kismet binds it at static-init; unset matches
 * the manager-absent legacy path: returns false and callers fall back to reading the CDO directly.
 */
using FGetBlueprintCompilationManagerDefaultValueHook = bool (*)(const UClass* ForClass, const FProperty* Property, FString& OutDefaultValueAsString);

BLUEPRINTGRAPH_API void SetBlueprintCompilationManagerDefaultValueHook(FGetBlueprintCompilationManagerDefaultValueHook Hook);
BLUEPRINTGRAPH_API FGetBlueprintCompilationManagerDefaultValueHook GetBlueprintCompilationManagerDefaultValueHook();
