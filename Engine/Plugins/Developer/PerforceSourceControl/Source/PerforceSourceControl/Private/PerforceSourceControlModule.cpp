// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "PerforceSourceControlModule.h"

#include "Features/IModularFeatures.h"
#include "Misc/App.h"
#include "PerforceConnection.h"
#include "PerforceSourceControlOperations.h"
#include "PerforceSourceControlSettings.h"

THIRD_PARTY_INCLUDES_START
#include <p4/signaler.h>
THIRD_PARTY_INCLUDES_END

#define LOCTEXT_NAMESPACE "PerforceSourceControl"

void FPerforceSourceControlModule::StartupModule()
{
#if !PLATFORM_WINDOWS
	// Each connection registers with the process-wide p4api signaler, whose list is unsynchronized outside Windows.
	signaler.Disable();
#endif // !PLATFORM_WINDOWS

	// Register our operations
	IPerforceSourceControlWorker::RegisterWorkers();

	// Bind our source control provider to the editor
	IModularFeatures::Get().RegisterModularFeature( "SourceControl", &PerforceSourceControlProvider );
}

void FPerforceSourceControlModule::ShutdownModule()
{
	// shut down the provider, as this module is going away
	PerforceSourceControlProvider.Close();

	// unbind provider from editor
	IModularFeatures::Get().UnregisterModularFeature( "SourceControl", &PerforceSourceControlProvider );
}

IMPLEMENT_MODULE(FPerforceSourceControlModule, PerforceSourceControl);

#undef LOCTEXT_NAMESPACE
