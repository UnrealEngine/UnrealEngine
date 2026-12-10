// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Logging/LogMacros.h"

// Single source for the plugin's log category. Multiple .cpps in this module
// log to LogIoStorePrioritization; placing DECLARE_LOG_CATEGORY_EXTERN here
// (with #pragma once) is the only way to keep the declaration ODR-safe under
// unity builds — putting the DECLARE at file scope in two .cpps trips
// C2011 'FLogCategoryLogIoStorePrioritization': 'struct' type redefinition
// when the unity merge combines both TUs.
//
// The matching DEFINE_LOG_CATEGORY lives in IoStorePrioritizationSystem.cpp.
DECLARE_LOG_CATEGORY_EXTERN(LogIoStorePrioritization, Log, All);
