// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "CoreTypes.h"

class UInteractiveTool;
class UInteractiveToolPropertySet;

/** Struct for some static helper functions to store tool properties. */
class FMeshPaintToolSettingHelpers
{
public:
	/** Store properties in a property set for later restore in a session. This saves settings per base class so that different class hierarchies can share their base class data. */
	static void SavePropertiesForClassHierarchy(UInteractiveTool* InTool, UInteractiveToolPropertySet* InProperties);
	/** Restore properties in a property that were saved in this session. This restores settings per base class so that different class hierarchies can share their base class data. */
	static void RestorePropertiesForClassHierarchy(UInteractiveTool* InTool, UInteractiveToolPropertySet* InProperties);
private:
	/** Get unique string used to identify property set in cache. */
	static TCHAR const* GetCacheIdentifier();
};
