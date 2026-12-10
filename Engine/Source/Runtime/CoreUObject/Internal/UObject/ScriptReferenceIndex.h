// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#if WITH_EDITOR

#include "Containers/Array.h"

class UClass;
class UStruct;

/**
 * Which classes refer to which, by the array every UStruct keeps of the objects its bytecode and properties refer to
 * (UStruct::ScriptAndPropertyObjectReferences). Reinstancing asks which classes refer to the class it replaces, so
 * that their bytecode can be rewritten, rather than visiting every class.
 *
 * A class is indexed by its own references and its functions', each under the class the referenced object is or is
 * in. References to native objects are not indexed: native classes are not reinstanced this way, and they are most of
 * what the arrays hold. A struct's class is marked to be indexed again at the next query as the struct links, loads,
 * collects its references or has them replaced (NotifyReferencesChanged); references added by any other means are
 * seen once the struct links again, which the Blueprint compiler does before it fills a function's. A function
 * destroyed before the next query leaves its class's entries behind, so a query verifies each class it returns
 * against the arrays.
 *
 * The index is kept only under the Verse UObject binding (verse.UObjectBinding), whose classes are the only ones a
 * query is made for today: with it off nothing is recorded and a query returns nothing. Turned on later, the first
 * query marks every loaded class.
 */
namespace UE::ScriptReferenceIndex
{
	/**
	 * Appends the classes whose bytecode or properties, or whose functions', refer to the class or to an object in it.
	 * Leaves out the class itself and classes being destroyed. Never returns a native class, nor anything for one.
	 * Appends nothing when the Verse UObject binding is off.
	 */
	UE_INTERNAL COREUOBJECT_API void GetReferencingClasses(const UClass* Class, TArray<UClass*>& OutClasses);

	/**
	 * Marks the struct's class to be indexed again at the next query. UStruct calls it as it links, loads, collects
	 * or has references replaced; a writer that adds to a struct's array by other means, outside a link, should too.
	 */
	UE_INTERNAL COREUOBJECT_API void NotifyReferencesChanged(UStruct* Struct);

	namespace Private
	{
		/** Takes a class being destroyed out of the index. */
		void OnStructDestroyed(UStruct* Struct);
	}
}

#endif // WITH_EDITOR
