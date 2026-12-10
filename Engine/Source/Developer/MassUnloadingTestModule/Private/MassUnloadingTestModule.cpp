// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Modules/ModuleManager.h"

/**
 * Module hosting Mass element types and processors used as unload fodder by module-unloading tests.
 * Deliberately not referenced by any load list: tests load it on demand via FModuleManager and
 * simulate its unload by broadcasting FCoreUObjectDelegates::CompiledInUObjectsRemovedDelegate.
 */
class FMassUnloadingTestModule : public IModuleInterface
{
};

IMPLEMENT_MODULE(FMassUnloadingTestModule, MassUnloadingTestModule)
