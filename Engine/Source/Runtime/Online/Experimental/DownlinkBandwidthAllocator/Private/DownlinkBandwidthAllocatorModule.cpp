// Copyright Epic Games, Inc. All Rights Reserved.

#include "Modules/ModuleManager.h"

// DownlinkBandwidthAllocator module
// All lifecycle work lives in UDownlinkBandwidthAllocatorSubsystem::Initialize/Deinitialize,
// so the module itself needs no startup behaviour.

IMPLEMENT_MODULE(FDefaultModuleImpl, DownlinkBandwidthAllocator)
