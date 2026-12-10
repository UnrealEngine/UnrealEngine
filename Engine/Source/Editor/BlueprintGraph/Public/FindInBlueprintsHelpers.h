// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Containers/UnrealString.h"
#include "UObject/ObjectMacros.h"

#include "FindInBlueprintsHelpers.generated.h"

class UClass;
class UFunction;

// Whether the Find-in-Blueprints window allows the user to load and resave all assets with out-of-date Blueprint search metadata
UENUM()
enum class EFiBIndexAllPermission
{
	// Users may not automatically load all Blueprints with out-of-date search metadata
	None,
	// Users may automatically load all Blueprints with out-of-date search metadata, but not resave
	LoadOnly,
	// Users may automatically checkout, load and resave all Blueprints with out-of-date search metadata
	CheckoutAndResave
};

// Function-origin search helpers used by K2 node search-metadata indexing. Relocated (together
// with EFiBIndexAllPermission, which UBlueprintEditorSettings reflects) from Kismet's
// FindInBlueprints.h, which re-exposes them for its own consumers; the rest of the
// FindInBlueprintsHelpers namespace remains Kismet-owned.
namespace FindInBlueprintsHelpers
{
	/** Utility function to find the ancestor class or interface from which a function is inherited. */
	BLUEPRINTGRAPH_API UClass* GetFunctionOriginClass(const UFunction* Function);

	/** Constructs a search term for a function using Find-in-Blueprints search syntax */
	BLUEPRINTGRAPH_API bool ConstructSearchTermFromFunction(const UFunction* Function, FString& SearchTerm);
}
