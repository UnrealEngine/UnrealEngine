// Copyright Epic Games, Inc. All Rights Reserved.
#pragma once
#include "CoreMinimal.h"
class UMaterial;
/**
 * Bridges editor-only MaterialEditor-module entry points into Engine without an Engine->MaterialEditor link dependency.
 * The MaterialEditor module binds these on startup.
 */
struct FMaterialEditorBridge
{
	/** Initializes default expressions on a freshly-loaded uncooked material missing them (FMaterialEditorUtilities::InitExpressions). */
	static ENGINE_API TFunction<void(UMaterial*)> InitExpressions;

	/** Rebuilds any open material instance editors for the given base material (UMaterialEditingLibrary::RebuildMaterialInstanceEditors). */
	static ENGINE_API TFunction<void(UMaterial*)> RebuildMaterialInstanceEditors;
};
