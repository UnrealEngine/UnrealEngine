// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Modules/ModuleInterface.h"

// The interface of the AutoRTFMTestsReloadable module, which tests load with
// FModuleManager::LoadModuleChecked and call only through this interface, so
// that nothing links against the module's image.
class IAutoRTFMTestsReloadable : public IModuleInterface
{
public:
	// How many times the module has started up in its image's lifetime. A
	// module whose image was really unloaded starts again from one when it is
	// next loaded, while one whose image stayed resident, as it does in a
	// monolithic build or one that merges modules, keeps counting.
	virtual int StartupCount() const = 0;

	// Two functions that each call a C function of their own, which a coverage
	// build reports covered only if it ran in closed context. Calling one from
	// each of two loads of the module shows whether coverage survives a reload.
	virtual void CoverageFirst(int* Value) = 0;
	virtual void CoverageSecond(int* Value) = 0;
};
