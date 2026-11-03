// Copyright Epic Games, Inc. All Rights Reserved.

#include "DoodleModule.h"
#include "DoodleLog.h"
#include "DoodleSceneProviderRegistry.h"
#include "Modules/ModuleManager.h"

DEFINE_LOG_CATEGORY(LogDoodle);

namespace UE::Doodle
{

void FDoodleModule::ShutdownModule()
{
	FSceneProviderRegistry::TearDown();
}

} // UE::Doodle

IMPLEMENT_MODULE(UE::Doodle::FDoodleModule, Doodle);
