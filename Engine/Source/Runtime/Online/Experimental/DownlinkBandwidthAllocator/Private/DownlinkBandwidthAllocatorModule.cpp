// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Modules/ModuleManager.h"

// DownlinkBandwidthAllocator module
// All lifecycle work lives in UDownlinkBandwidthAllocatorSubsystem::Initialize/Deinitialize,
// so the module itself needs no startup behaviour.

IMPLEMENT_MODULE(FDefaultModuleImpl, DownlinkBandwidthAllocator)
