// Copyright Epic Games, Inc. All Rights Reserved.

#include "HAL/Platform.h"			// For TCHAR
#include "Misc/Build.h"				// For UE_BUILD_SHIPPING
#include "Misc/CoreMiscDefines.h"	// For UE_INTERNAL

#if !UE_BUILD_SHIPPING

class UObject;
class UStruct;
class FOutputDevice;

/**
 *	Utility functions and console commands that print UObject state information.
 *	Can be used in a debugger as well.
**/

namespace UE
{

/**
 * Lists all objects under a specified parent.
 * 
 * @param Object The outer object to use.
 * @param OutputDevice The output device to print to (can be NULL).
 */
UE_INTERNAL void PrintObjectsInOuter(UObject* Object, FOutputDevice* OutputDevice = nullptr);

/**
 * Lists all objects with a given name.
 *
 * @param ObjectName The name to search for.
 * @param OutputDevice The output device to print to (can be NULL).
 */
UE_INTERNAL void PrintObjectsWithName(const TCHAR* ObjectName, FOutputDevice* OutputDevice = nullptr);

/**
 * Lists the properties of a UStruct instance.
 *
 * @param Struct The type of the UStruct instance.
 * @param StructData The data of the UStruct instance.
 * @param bIncludeinitializationState If true the function will also output the initialization state of the properties.
 * @param OutputDevice The output device to print to (can be NULL).
 */
UE_INTERNAL void PrintStructProperties(UStruct* Struct, void* StructData, bool bIncludeinitializationState = false, FOutputDevice* OutputDevice = nullptr);

/**
 * Lists the property values of an object.
 *
 * @param Object The object to use.
 * @param bIncludeinitializationState If true the function will also output the initialization state of the properties.
 * @param OutputDevice The output device to print to (can be NULL).
 */
UE_INTERNAL void PrintObjectProperties(UObject* Object, bool bIncludeinitializationState = false, FOutputDevice* OutputDevice = nullptr);

/**
 * Outputs an object's archetype.
 *
 * @param Object The object to use.
 * @param OutputDevice The output device to print to (can be NULL).
 */
UE_INTERNAL void PrintObjectArchetype(UObject* Object, FOutputDevice* OutputDevice = nullptr);

/**
 * Outputs an object's IDO (Instance Data Object).
 *
 * @param Object The object to use.
 * @param OutputDevice The output device to print to (can be NULL).
 */
UE_INTERNAL void PrintObjectIDO(UObject* Object, FOutputDevice* OutputDevice = nullptr);

} // namespace UE

#endif // !UE_BUILD_SHIPPING
