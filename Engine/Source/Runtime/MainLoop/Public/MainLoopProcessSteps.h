// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "AutoRTFM/AutoRTFMUE.h"
#include "Containers/ArrayView.h"
#include "Containers/UnrealString.h"
#include "MainLoopStep.h"
#include "Templates/FunctionFwd.h"

#define UE_API MAINLOOP_API

class FFeedbackContext;
class FOutputDeviceError;

namespace UE::MainLoop
{

// An id has one publisher: a host leaves these to a table that publishes them (CoreUObject with the Verse VM,
// Application), since a second publish under an id is fatal.
// Publish under Steps::AutoRTFM before its init to roll back writes made with EWriteFlags::CustomRollback.
struct FAutoRTFMSettings
{
	AutoRTFM::RollbackWriteFn RollbackWrite = nullptr;
};

// Publish under Steps::Platform before its init to set GError and GWarn. Null keeps the device of the platform.
struct FOutputDeviceSettings
{
	FOutputDeviceError* Error = nullptr;
	FFeedbackContext* Warn = nullptr;
};

// The functions of the process table in MainLoopSteps.inl.
UE_API void InitGameThreadStep(FContext& Context);
UE_API void EnableLogBacklogStep(FContext& Context);
UE_API void InitCommandLineStep(FContext& Context);
UE_API void InitNamedEventsStep(FContext& Context);
UE_API void InitTerminationHandlerStep(FContext& Context);
UE_API void InitPlatformStep(FContext& Context);
UE_API void PreInitPlatformStep(FContext& Context);
UE_API void ExpandCommandLineStep(FContext& Context);
UE_API void InitTraceStep(FContext& Context);
UE_API void InitMemoryTrackingStep(FContext& Context);
UE_API void InitLoggingStep(FContext& Context);
UE_API void InitStdOutStep(FContext& Context);
UE_API void InitFileSystemStep(FContext& Context);
AUTORTFM_DISABLE UE_API void InitAutoRTFMStep(FContext& Context);

UE_API void EnginePreExitStep(FContext& Context);
UE_API void PreExitStep(FContext& Context);
UE_API void ExitPlatformStep(FContext& Context);
UE_API void ExitLoggingStep(FContext& Context);
UE_API void ExitTraceStep(FContext& Context);
AUTORTFM_DISABLE UE_API void ExitAutoRTFMStep(FContext& Context);

// Launch runs the functions below from its own init and exit instead of adding the steps that call them.
UE_API void InitGameThread();
// GError and GWarn, which fatal errors report through. Null picks the devices of the platform without an application.
UE_API void InitOutputDevices(FOutputDeviceError* Error = nullptr, FFeedbackContext* Warn = nullptr);
UE_API void InitPlatform();
UE_API void InitNamedEvents(const TCHAR* CommandLine);
UE_API void InitMemoryTracking(const TCHAR* CommandLine);
UE_API void InitLogging();
// Layers the platform files the command line asks for (network, pak, sandbox, profiling, log) over the physical one.
// OnPakMountFailed gets the errors of the pak files that failed to mount and returns false to give up.
UE_API bool InitPlatformFiles(const TCHAR* CommandLine, TFunctionRef<bool(TConstArrayView<FString>)> OnPakMountFailed);
UE_API void BroadcastPreExit();
UE_API void BroadcastExit();
UE_API void ExitIoThreadPool();
// Logs the exit and tears the platform down. The config exits between this and ExitLogging, which its warnings need.
UE_API void ExitPlatform();
UE_API void ExitLogging();

} // namespace UE::MainLoop

#undef UE_API
