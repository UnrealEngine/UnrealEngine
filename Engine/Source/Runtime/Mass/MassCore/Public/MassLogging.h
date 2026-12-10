// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Stats/Stats.h"

#include "Containers/UnrealString.h"
#include "Containers/Utf8String.h"
#include "Logging/LogMacros.h"
#include "Logging/LogVerbosity.h"
#include "Trace/Config.h"
#include <atomic>

#define UE_API MASSCORE_API

UE_API DECLARE_LOG_CATEGORY_EXTERN(LogMass, Warning, All);

DECLARE_STATS_GROUP(TEXT("Mass"), STATGROUP_Mass, STATCAT_Advanced);
DECLARE_CYCLE_STAT_EXTERN(TEXT("Mass Total Frame Time"), STAT_Mass_Total, STATGROUP_Mass, UE_API);

struct FLogCategoryBase;
class UObject;

/**
 * Recording gate for Mass code that cannot depend on the Engine module. Mirrors the shape of the Engine's
 * UE_DEBUG_RECORDING_ENABLED (VisualLoggerDefines.h): recording is available through the visual logger
 * and/or minimal Insights traces. The first term mirrors ENABLE_VISUAL_LOG (EngineDefines.h) expanded to
 * its Core-level constituents - keep the two in sync until these defines get hoisted to a Core-level
 * header. Must never evaluate to 0 where UE_DEBUG_RECORDING_ENABLED is 1, or the macros below would
 * silently stop recording while the rest of the engine keeps recording.
 */
#define UE_MASS_RECORDING_ENABLED ((PLATFORM_DESKTOP && !NO_LOGGING && (!(UE_BUILD_SHIPPING || UE_BUILD_TEST) || WITH_EDITOR)) || (UE_TRACE_MINIMAL_ENABLED && !NO_LOGGING))

namespace UE::Mass::Logging
{

/**
 * A recording sink for Mass log messages. An instance is published as a unit via BindHooks, so concurrent
 * readers always observe a consistent set of functions. All members must be non-null on a bound instance.
 */
struct FHooks
{
	/** Whether the sink is currently recording; gates the (potentially costly) message formatting. */
	bool (*IsRecordingFn)() = nullptr;
	/** Receives the preformatted message; Verbosity is the one the emitting macro was invoked with. */
	void (*CategorizedLogFn)(const UObject* LogOwner, const FLogCategoryBase& Category, ELogVerbosity::Type Verbosity, const TCHAR* Message) = nullptr;
	/** Mirror of FVisualLogger::Redirect: associates FromObject's future messages with ToObject. */
	void (*RedirectFn)(const UObject* FromObject, const UObject* ToObject) = nullptr;
};

/** The active recording sink; null when unbound (not recording). Read via GetHooks(), write via BindHooks(). */
extern UE_API std::atomic<const FHooks*> ActiveHooks;

/**
 * Publishes Hooks as the active recording sink; pass null to unbind. Hooks must outlive the binding
 * (typically a static). The swap is atomic: concurrent log calls observe either the previous sink or the
 * new one, never a mix. The MassEntity module binds the Engine's FVisualLogger this way at startup
 * (see MassEntityModule.cpp); projects can bind their own sink instead.
 */
UE_API void BindHooks(const FHooks* Hooks);

inline const FHooks* GetHooks()
{
	return ActiveHooks.load(std::memory_order_acquire);
}

/** Whether a recording sink is bound and currently recording. */
inline bool IsRecording()
{
	const FHooks* Hooks = GetHooks();
	return Hooks && (*Hooks->IsRecordingFn)();
}

inline void Redirect(const UObject* FromObject, const UObject* ToObject)
{
	if (const FHooks* Hooks = GetHooks())
	{
		(*Hooks->RedirectFn)(FromObject, ToObject);
	}
}

} // namespace UE::Mass::Logging

/**
 * Logging macros for Mass code below the Engine module; the Mass equivalents of UE_VLOG_UELOG /
 * UE_CVLOG_UELOG / REDIRECT_OBJECT_TO_VLOG. Every call emits a regular UE_LOGF line; additionally, when a
 * recording sink is bound and recording, the message gets recorded there too. Formatting for the recording
 * side happens only once the recording check passed, through a hook set read once per invocation. It goes
 * through FUtf8String::Printf so the narrow format string keeps its narrow specifier meanings (which also
 * re-imposes the usual format-argument checks), then converts once to the TCHAR the hook takes.
 */
#if UE_MASS_RECORDING_ENABLED

#define UE_MASS_DEBUG_LOGF(LogOwner, CategoryName, Verbosity, Format, ...) \
	do \
	{ \
		UE_LOGF(CategoryName, Verbosity, Format, ##__VA_ARGS__); \
		if (const UE::Mass::Logging::FHooks* MassLoggingHooks = UE::Mass::Logging::GetHooks(); MassLoggingHooks && (*MassLoggingHooks->IsRecordingFn)()) \
		{ \
			(*MassLoggingHooks->CategorizedLogFn)(LogOwner, CategoryName, ELogVerbosity::Verbosity, *FString(FUtf8String::Printf(Format, ##__VA_ARGS__))); \
		} \
	} while (false)
#define UE_MASS_DEBUG_CLOGF(Condition, LogOwner, CategoryName, Verbosity, Format, ...) \
	do \
	{ \
		if (Condition) \
		{ \
			UE_MASS_DEBUG_LOGF(LogOwner, CategoryName, Verbosity, Format, ##__VA_ARGS__); \
		} \
	} while (false)
// Wide-format body shared by the deprecated UE_MASS_DEBUG_LOG and UE_MASS_DEBUG_CLOG, so that each of them reports itself rather than the other.
#define UE_PRIVATE_MASS_DEBUG_LOG(LogOwner, CategoryName, Verbosity, Format, ...) \
	do \
	{ \
		UE_LOG(CategoryName, Verbosity, Format, ##__VA_ARGS__); \
		if (const UE::Mass::Logging::FHooks* MassLoggingHooks = UE::Mass::Logging::GetHooks(); MassLoggingHooks && (*MassLoggingHooks->IsRecordingFn)()) \
		{ \
			(*MassLoggingHooks->CategorizedLogFn)(LogOwner, CategoryName, ELogVerbosity::Verbosity, *FString::Printf(Format, ##__VA_ARGS__)); \
		} \
	} while (false)
#define UE_MASS_DEBUG_LOG(LogOwner, CategoryName, Verbosity, Format, ...) UE_DEPRECATED_MACRO(6.0, "UE_MASS_DEBUG_LOG has been deprecated, please use UE_MASS_DEBUG_LOGF instead.") \
	UE_PRIVATE_MASS_DEBUG_LOG(LogOwner, CategoryName, Verbosity, Format, ##__VA_ARGS__)
#define UE_MASS_DEBUG_CLOG(Condition, LogOwner, CategoryName, Verbosity, Format, ...) UE_DEPRECATED_MACRO(6.0, "UE_MASS_DEBUG_CLOG has been deprecated, please use UE_MASS_DEBUG_CLOGF instead.") \
	do \
	{ \
		if (Condition) \
		{ \
			UE_PRIVATE_MASS_DEBUG_LOG(LogOwner, CategoryName, Verbosity, Format, ##__VA_ARGS__); \
		} \
	} while (false)
#define UE_MASS_DEBUG_REDIRECT(Src, Dest) UE::Mass::Logging::Redirect(Src, Dest)

#else

#define UE_MASS_DEBUG_LOGF(LogOwner, CategoryName, Verbosity, Format, ...) do { UE_LOGF(CategoryName, Verbosity, Format, ##__VA_ARGS__); } while (false)
#define UE_MASS_DEBUG_CLOGF(Condition, LogOwner, CategoryName, Verbosity, Format, ...) do { UE_CLOGF(Condition, CategoryName, Verbosity, Format, ##__VA_ARGS__); } while (false)
#define UE_MASS_DEBUG_LOG(LogOwner, CategoryName, Verbosity, Format, ...) UE_DEPRECATED_MACRO(6.0, "UE_MASS_DEBUG_LOG has been deprecated, please use UE_MASS_DEBUG_LOGF instead.") do { UE_LOG(CategoryName, Verbosity, Format, ##__VA_ARGS__); } while (false)
#define UE_MASS_DEBUG_CLOG(Condition, LogOwner, CategoryName, Verbosity, Format, ...) UE_DEPRECATED_MACRO(6.0, "UE_MASS_DEBUG_CLOG has been deprecated, please use UE_MASS_DEBUG_CLOGF instead.") do { UE_CLOG(Condition, CategoryName, Verbosity, Format, ##__VA_ARGS__); } while (false)
#define UE_MASS_DEBUG_REDIRECT(Src, Dest)

#endif // UE_MASS_RECORDING_ENABLED

#undef UE_API
