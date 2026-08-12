// Copyright Epic Games, Inc. All Rights Reserved.

#include "Modules/ModuleManager.h"

// DownlinkBandwidthMeasurementTool module
// Hosts a game-instance-scoped owner of downlink bandwidth measurement.
// All lifecycle work lives in UDownlinkBandwidthMeasurementToolSubsystem::Initialize/Deinitialize,
// so the module itself needs no startup behaviour.

IMPLEMENT_MODULE(FDefaultModuleImpl, DownlinkBandwidthMeasurementTool)
