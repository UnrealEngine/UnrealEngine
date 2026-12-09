// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "CoreTypes.h"
#include "Containers/Array.h"
#include "Containers/UnrealString.h"
#include "UObject/NameTypes.h"

class UClass;
class UWidgetBlueprint;
struct FViewModelWidgetConnections;
struct FWidgetConnectionEntry;

/** Maps every connection on a WidgetBlueprint into one unified row shape. */
class FWidgetConnectionMapper
{
public:
	/** WidgetBlueprint's connections, the analysis extensions' first, unsorted. Empty for a null WidgetBlueprint. */
	[[nodiscard]] static TArray<FWidgetConnectionEntry> MapConnections(const UWidgetBlueprint* WidgetBlueprint);

	/** The analysis extensions' Widget Blueprints that use SourceClass. False when no extension reads SourceClass. */
	[[nodiscard]] static bool MapSourceClassConnections(const UClass& SourceClass, TArray<FViewModelWidgetConnections>& OutWidgets);
};
