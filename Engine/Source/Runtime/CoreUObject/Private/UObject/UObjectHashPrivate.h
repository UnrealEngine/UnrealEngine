// Copyright Epic Games, Inc. All Rights Reserved.

/*=============================================================================
	UObjectHashPrivate.h: UObjectHash functions for use only within CoreUObject
=============================================================================*/

#pragma once

#include "UObject/UObjectHash.h"

/**
 * Approximate version of StaticFindObjectFastInternal that may return a false positive - i.e. the object does not exist but the function returns true.
 * Will not return a false negative - i.e. if the object does exist, this function must return true
 *
 * @param	InOuter			The direct outer to search within. Must be non-null.
 * @param	ObjectName		The object name to search for.
 * @return	Returns a true if the object may possibly exist, false if it definitely does not exist.
 */
AUTORTFM_OPEN bool DoesObjectPossiblyExist(const UObject* InOuter, FName ObjectName);

/**
 * Returns true if any object has this package as its outer or its external package, unfiltered by flags
 * or by the outer's external package. May return true for objects that are being destroyed.
 */
AUTORTFM_OPEN bool DoesPackagePossiblyHaveObjects(const UPackage* Package);
