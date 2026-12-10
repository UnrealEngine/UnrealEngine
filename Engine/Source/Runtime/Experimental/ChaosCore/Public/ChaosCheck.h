// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Misc/AssertionMacros.h"


#if CHAOS_CHECKED
#define CHAOS_CHECK(Condition) check(Condition)
#define CHAOS_ENSURE(Condition) ensure(Condition)
#define CHAOS_ENSURE_MSG(InExpression, InFormat, ... ) ensureMsgf(InExpression, InFormat, ##__VA_ARGS__)

// #TODO: remove once cooking is working FORT-242999
// downgrading all severity to Log
#define CHAOS_LOGF(InLog, InSeverity, InFormat, ...) UE_LOGF(InLog, Log, InFormat, ##__VA_ARGS__)
#define CHAOS_LOG(InLog, InSeverity, InFormat, ...) UE_DEPRECATED_MACRO(6.0, "CHAOS_LOG has been deprecated, please use CHAOS_LOGF instead.") UE_LOG(InLog, Log, InFormat, ##__VA_ARGS__)
#define CHAOS_CLOGF(InExpression, InLog, InSeverity, InFormat, ...) UE_CLOGF(InExpression, InLog, Log, InFormat, ##__VA_ARGS__)
#define CHAOS_CLOG(InExpression, InLog, InSeverity, InFormat, ...) UE_DEPRECATED_MACRO(6.0, "CHAOS_CLOG has been deprecated, please use CHAOS_CLOGF instead.") UE_CLOG(InExpression, InLog, Log, InFormat, ##__VA_ARGS__)
//#define CHAOS_LOGF(InLog, InSeverity, InFormat, ...) UE_LOGF(InLog, InSeverity, InFormat, ##__VA_ARGS__)
//#define CHAOS_CLOGF(InExpression, InLog, InSeverity, InFormat, ...) UE_CLOGF(InExpression, InLog, InSeverity, InFormat, ##__VA_ARGS__)

#else
#define CHAOS_CHECK(Condition) (!!(Condition))
#define CHAOS_ENSURE(Condition) (!!(Condition))
#define CHAOS_ENSURE_MSG(InExpression, InFormat, ... ) (!!(InExpression))
#define CHAOS_LOGF(InLog, InSeverity, InFormat, ...)
#define CHAOS_LOG(InLog, InSeverity, InFormat, ...) UE_DEPRECATED_MACRO(6.0, "CHAOS_LOG has been deprecated, please use CHAOS_LOGF instead.")
#define CHAOS_CLOGF(InExpression, InLog, InSeverity, InFormat, ...) (!!(InExpression))
#define CHAOS_CLOG(InExpression, InLog, InSeverity, InFormat, ...) UE_DEPRECATED_MACRO(6.0, "CHAOS_CLOG has been deprecated, please use CHAOS_CLOGF instead.") (!!(InExpression))
#endif
