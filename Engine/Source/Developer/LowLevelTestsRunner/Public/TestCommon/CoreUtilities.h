// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "CoreMinimal.h"
#include "Async/TaskGraphInterfaces.h"

void InitOutputDevices();

void InitIOThreadPool(bool bMultiThreaded = false, int32 StackSize = 128 * 1024);

void InitThreadPool(bool bMultiThreaded = false, int32 StackSize = 128 * 1024);

void InitBackgroundPriorityThreadPool(bool bMultiThreaded = false, int32 StackSize = 128 * 1024);

void InitAllThreadPools(bool bMultiThreaded = false);

void InitConfig();

void InitDerivedDataCache();

void CleanupThreadPool();

void CleanupIOThreadPool();

void CleanupBackgroundPriorityThreadPool();

#if WITH_EDITOR
void InitEditorThreadPools(bool bMultiThreaded);
void CleanupLargeThreadPool();
#endif

void CleanupAllThreadPools();

void InitTaskGraph(bool bMultiThreaded = false, ENamedThreads::Type ThreadToAttach = ENamedThreads::GameThread);

void CleanupTaskGraph();

void InitTaskGraphAndDependencies(bool bMultiThreaded = false);

void CleanupTaskGraphAndDependencies();

void CleanupPlatform();