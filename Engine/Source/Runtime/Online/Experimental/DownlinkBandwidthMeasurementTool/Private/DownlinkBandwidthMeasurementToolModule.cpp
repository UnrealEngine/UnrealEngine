// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Modules/ModuleManager.h"

// DownlinkBandwidthMeasurementTool module
// Hosts UDownlinkBandwidthMeasurementToolSubsystem, a process-wide engine subsystem that owns
// downlink bandwidth measurement. All lifecycle work lives in its Initialize/Deinitialize,
// so the module itself needs no startup behaviour.

IMPLEMENT_MODULE(FDefaultModuleImpl, DownlinkBandwidthMeasurementTool)
