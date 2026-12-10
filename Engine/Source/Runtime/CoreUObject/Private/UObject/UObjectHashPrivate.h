// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

/*=============================================================================
	UObjectHashPrivate.h: UObjectHash functions for use only within CoreUObject
=============================================================================*/

#pragma once

#include "UObject/UObjectHash.h"

/**
 * Version of StaticFindObjectFastInternal that only tests if an object with the name exists in the outer. It applies no class or flag filter, so it also finds objects that StaticFindObjectFastInternal excludes.
 *
 * @param	InOuter			The direct outer to search within. Must be non-null.
 * @param	ObjectName		The object name to search for.
 * @return	Returns true if an object with the name is hashed in the outer, false if not.
 */
AUTORTFM_OPEN bool DoesObjectPossiblyExist(const UObject* InOuter, FName ObjectName);

/**
 * Returns true if any object has this package as its outer or its external package, unfiltered by flags
 * or by the outer's external package. May return true for objects that are being destroyed.
 */
AUTORTFM_OPEN bool DoesPackagePossiblyHaveObjects(const UPackage* Package);
