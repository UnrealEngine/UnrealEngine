// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include <pthread.h>
#include <emscripten/threading.h>
#include "Runtime/Core/Private/HAL/PThreadRunnableThread.h"

/**
 * Wasm implementation of the Pthreads
 */
class FWasmRunnablePThread
	: public FRunnableThreadPThread
{
protected:

	virtual ~FWasmRunnablePThread()
	{
		// Call the parent destructor body before the parent does it - see comment on that function for explanation why.
EM_ASM_({ console.log("~FWasmPlatformProcess DESTROY [" + $0 + "]"); }, this);
		FRunnableThreadPThread_DestructorBody();
	}

	// FRunnableThreadPThread interface

	virtual int CreateThreadWithName(pthread_t* HandlePtr, pthread_attr_t* AttrPtr, PthreadEntryPoint Proc, void* Arg, const ANSICHAR* Name) override
	{
		int rc = pthread_create(HandlePtr, AttrPtr, Proc, Arg);
		if (rc == 0)
		{
			emscripten_set_thread_name(*HandlePtr, Name);
//EM_ASM_ARGS({ var str = UTF8ToString($0); console.log("*** CreateThreadWithName [" + str + "]"); }, Name);
		}
		return rc;
	}
};
