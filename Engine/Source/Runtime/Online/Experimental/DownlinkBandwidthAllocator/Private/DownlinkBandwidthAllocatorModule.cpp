// Copyright Epic Games, Inc. All Rights Reserved.

#include "Modules/ModuleManager.h"

// DownlinkBandwidthAllocator module
// Hosts a game-instance-scoped owner of downlink bandwidth allocation policy.
// All lifecycle work lives in UDownlinkBandwidthAllocatorSubsystem::Initialize/Deinitialize,
// so the module itself needs no startup behaviour.

IMPLEMENT_MODULE(FDefaultModuleImpl, DownlinkBandwidthAllocator)
