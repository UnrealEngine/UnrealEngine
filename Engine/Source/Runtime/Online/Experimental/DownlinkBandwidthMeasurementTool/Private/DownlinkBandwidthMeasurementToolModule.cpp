// Copyright Epic Games, Inc. All Rights Reserved.

#include "Modules/ModuleManager.h"

// DownlinkBandwidthMeasurementTool module
// Hosts UDownlinkBandwidthMeasurementToolSubsystem, a process-wide engine subsystem that owns
// downlink bandwidth measurement. All lifecycle work lives in its Initialize/Deinitialize,
// so the module itself needs no startup behaviour.

IMPLEMENT_MODULE(FDefaultModuleImpl, DownlinkBandwidthMeasurementTool)
