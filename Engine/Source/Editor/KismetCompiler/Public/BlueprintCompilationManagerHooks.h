// Copyright Epic Games, Inc. All Rights Reserved.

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

KISMETCOMPILER_API void SetBlueprintCompilationManagerDefaultValueHook(FGetBlueprintCompilationManagerDefaultValueHook Hook);
KISMETCOMPILER_API FGetBlueprintCompilationManagerDefaultValueHook GetBlueprintCompilationManagerDefaultValueHook();
