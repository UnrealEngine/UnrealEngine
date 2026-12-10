// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "TickableEditorObject.h"
#include "Tickable.h"

#if WITH_EDITOR

FTickableObjectBase::FTickableStatics& FTickableEditorObject::GetStatics()
{
	// Intentionally leaked (never destroyed): the registry lives for the whole process, and a
	// function-local static with a non-trivial destructor would register an atexit handler against
	// this module's CRT. The first call can come from another module's static init / DllMain (e.g.
	// UnrealEd's GConvexDecompositionNotification), where cross-module onexit registration crashes.
	static FTickableStatics* Singleton = new FTickableStatics();
	return *Singleton;
}

FTickableObjectBase::FTickableStatics& FTickableCookObject::GetStatics()
{
	// See FTickableEditorObject::GetStatics — intentionally leaked to avoid cross-module atexit.
	static FTickableStatics* Singleton = new FTickableStatics();
	return *Singleton;
}

FTickableObjectBase* FTickableEditorObject::ObjectBeingTicked = nullptr;
FTickableObjectBase* FTickableCookObject::ObjectBeingTicked = nullptr;

#endif // WITH_EDITOR
