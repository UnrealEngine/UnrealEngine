// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

class UObjectBase;

namespace UE::GC::Private
{
	/**
	 * Calls the virtual UObjectBase::BeginDestroy and FinishDestroy and makes sure these calls are properly routed back to the base class functions.
	 * INTENTIONALLY PRIVATE and not exposed in a public header: nothing except the garbage collector and StaticAllocateObject
	 * should ever call ConditionalBeginDestroy/ConditionalFinishDestroy (or BeginDestroy/FinishDestroy).
	 */
	class FUObjectCleanup
	{
	public:
		/**
		 * Sets RF_BeginDestroyed and calls BeginDestroy on the object, unless BeginDestroy has already been called.
		 * @return True if BeginDestroy was called, false if the object was already marked with RF_BeginDestroyed.
		 */
		static bool ConditionalBeginDestroy(UObjectBase* Obj);
		/**
		 * Sets RF_FinishDestroyed and calls FinishDestroy on the object, unless FinishDestroy has already been called.
		 * Also invalidates weak pointers to the object and removes it from delete listeners.
		 * @return True if FinishDestroy was called, false if the object was already marked with RF_FinishDestroyed.
		 */
		static bool ConditionalFinishDestroy(UObjectBase* Obj);
		/** Returns true if the asynchronous cleanup started by BeginDestroy has finished and FinishDestroy can be called. */
		static bool IsReadyForFinishDestroy(UObjectBase* Obj);
	};
}
