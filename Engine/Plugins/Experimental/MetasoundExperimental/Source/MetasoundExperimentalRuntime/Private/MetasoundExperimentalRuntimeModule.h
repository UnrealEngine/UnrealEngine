// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Modules/ModuleInterface.h"

#if WITH_EDITOR
#include "Containers/Array.h"
#include "MetasoundDynamicInterfaceNodeUpdate.h"
#endif // WITH_EDITOR


class FMetasoundExperimentalRuntimeModule : public IModuleInterface
{
public:
	//~ Begin IModuleInterface API
	virtual void StartupModule() override;
	virtual void ShutdownModule() override;
	//~ End IModuleInterface API

private:
#if WITH_EDITOR
	// What RegisterNodeUpdates actually put in the node class registry. Shutdown unregisters from this rather
	// than from the specs, so it can only remove transforms this module owns.
	TArray<Metasound::Experimental::DynamicInterface::FNodeUpdateRegistration> NodeUpdateRegistrations;
#endif // WITH_EDITOR
};
