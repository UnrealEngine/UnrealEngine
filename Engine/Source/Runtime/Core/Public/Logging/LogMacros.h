// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Concepts/CompatibleCharType.h"
#include "Concepts/DerivedFrom.h"
#include "Concepts/StrictlyDerivedFrom.h"
#include "Containers/UnrealString.h"
#include "CoreTypes.h"
#include "HAL/PreprocessorHelpers.h"
#include "Logging/LogCategory.h"
#include "Logging/LogScopedCategoryAndVerbosityOverride.h"
#include "Logging/LogTrace.h"
#include "Logging/LogVerbosity.h"
#include "Misc/Build.h"
#include "String/FormatStringSan.h"
#include "Templates/IsArrayOrRefOfTypeByPredicate.h"
#include "Traits/IsCharEncodingCompatibleWith.h"

#include <atomic>
#include <stdarg.h>
#include <type_traits>

#ifndef UE_LOG_INCLUDE_SOURCE_LOCATION
	#define UE_LOG_INCLUDE_SOURCE_LOCATION 1
#endif

#if UE_LOG_INCLUDE_SOURCE_LOCATION || LOGTRACE_ENABLED
	#define UE_PRIVATE_LOG_USE_STATIC_RECORD 1
#else
	#define UE_PRIVATE_LOG_USE_STATIC_RECORD 0
#endif

// Define NO_LOGGING to strip out all writing to log files, OutputDebugString(), etc.

#if NO_LOGGING
	#undef COMPILED_IN_MINIMUM_VERBOSITY
	#define COMPILED_IN_MINIMUM_VERBOSITY Fatal
#elif !defined(COMPILED_IN_MINIMUM_VERBOSITY)
	#define COMPILED_IN_MINIMUM_VERBOSITY VeryVerbose
#elif !IS_MONOLITHIC && !UE_MERGED_MODULES
	#error COMPILED_IN_MINIMUM_VERBOSITY can only be defined in monolithic builds.
#endif

#define UE_LOG_EXPAND_IS_FATAL(Verbosity, ActiveBlock, InactiveBlock) UE_JOIN(UE_LOG_EXPAND_IS_FATAL_, Verbosity)(ActiveBlock, InactiveBlock)

#define UE_LOG_EXPAND_IS_FATAL_Fatal(      ActiveBlock, InactiveBlock) ActiveBlock
#define UE_LOG_EXPAND_IS_FATAL_Error(      ActiveBlock, InactiveBlock) InactiveBlock
#define UE_LOG_EXPAND_IS_FATAL_Warning(    ActiveBlock, InactiveBlock) InactiveBlock
#define UE_LOG_EXPAND_IS_FATAL_Display(    ActiveBlock, InactiveBlock) InactiveBlock
#define UE_LOG_EXPAND_IS_FATAL_Log(        ActiveBlock, InactiveBlock) InactiveBlock
#define UE_LOG_EXPAND_IS_FATAL_Verbose(    ActiveBlock, InactiveBlock) InactiveBlock
#define UE_LOG_EXPAND_IS_FATAL_VeryVerbose(ActiveBlock, InactiveBlock) InactiveBlock
#define UE_LOG_EXPAND_IS_FATAL_All(        ActiveBlock, InactiveBlock) InactiveBlock
#define UE_LOG_EXPAND_IS_FATAL_SetColor(   ActiveBlock, InactiveBlock) InactiveBlock

#if DO_CHECK
	#define UE_LOG_SOURCE_FILE(File) File
#else
	#define UE_LOG_SOURCE_FILE(File) "Unknown"
#endif

namespace UE::Logging::Private
{

/** Data about a static basic log that is constant for every occurrence. */
struct FStaticBasicLogRecord
{
	union
	{
		const void* const VoidFormat = nullptr;
		const UTF8CHAR* const Format;
	};
	UE_IF(UE_LOG_INCLUDE_SOURCE_LOCATION,, inline static constexpr) const ANSICHAR* const File = nullptr;
	UE_IF(UE_LOG_INCLUDE_SOURCE_LOCATION,, inline static constexpr) const int32 Line = 0;
#if LOGTRACE_ENABLED
	mutable std::atomic<uint64> TraceId = 0;
#endif

#if !UE_PRIVATE_LOG_USE_STATIC_RECORD
	// Delete the address-of operator because it is unsafe to pass pointers to records
	// when they do not have static storage duration.
	FStaticBasicLogRecord* operator&() const = delete;
#endif
};

// Pass FStaticBasicLogRecord by value when the record is not static, because in that
// configuration it is simply a wrapper for the format string pointer.
#if UE_PRIVATE_LOG_USE_STATIC_RECORD
using FStaticBasicLogRecordParam = const FStaticBasicLogRecord&;
#else
using FStaticBasicLogRecordParam = FStaticBasicLogRecord;
#endif

template <ELogVerbosity::Type Verbosity>
FORCENOINLINE CORE_API void BasicLog(FStaticBasicLogRecordParam Log, const FLogCategoryBase* Category, ...);
CORE_API void BasicFatalLog(FStaticBasicLogRecordParam Log, const FLogCategoryBase* Category, ...);

CORE_API void DynamicBasicLog(const ANSICHAR* File, int32 Line, const FLogCategoryBase* Category, const FLogCategoryName& CategoryName, ELogVerbosity::Type Verbosity, void* ProgramCounter, const UTF8CHAR* Format, ...);
AUTORTFM_OPEN CORE_API void DynamicBasicLogV(const ANSICHAR* File, int32 Line, const FLogCategoryBase* Category, const FLogCategoryName& CategoryName, ELogVerbosity::Type Verbosity, void* ProgramCounter, const UTF8CHAR* Format, va_list Args);

UE_DEPRECATED(6.0, "Use UE_LOGF in place of UE_LOG. Change %s to %ls, %hs to %s, %S to %s.") inline void DeprecatedLog() {}
UE_DEPRECATED(6.0, "Use UE_CLOGF in place of UE_CLOG. Change %s to %ls, %hs to %s, %S to %s.") inline void DeprecatedCLog() {}

template <ELogVerbosity::Type Verbosity>
inline constexpr bool bIsFatal = (Verbosity & ELogVerbosity::VerbosityMask) == ELogVerbosity::Fatal;

// Tests CompileTimeVerbosity > Fatal to disable SetColor when non-fatal logging is disabled.
template <ELogVerbosity::Type Verbosity, ELogVerbosity::Type CompileTimeVerbosity>
inline constexpr bool bIsVerbosityCompiledIn = bIsFatal<Verbosity> ||
	((Verbosity & ELogVerbosity::VerbosityMask) <= CompileTimeVerbosity && CompileTimeVerbosity > ELogVerbosity::Fatal);

template <ELogVerbosity::Type Verbosity, CDerivedFrom<FLogCategoryBase> CategoryType>
consteval bool IsVerbosityCompiledInForCategory()
{
	if constexpr (!bIsVerbosityCompiledIn<Verbosity, ELogVerbosity::COMPILED_IN_MINIMUM_VERBOSITY>)
	{
		return false;
	}
	else if constexpr (CStrictlyDerivedFrom<CategoryType, FLogCategoryBase>)
	{
		return bIsVerbosityCompiledIn<Verbosity, CategoryType::CompileTimeVerbosity>;
	}
	else
	{
		return true;
	}
}

template <ELogVerbosity::Type Verbosity, CDerivedFrom<FLogCategoryBase> CategoryType>
inline constexpr bool bIsVerbosityCompiledInForCategory = IsVerbosityCompiledInForCategory<Verbosity, CategoryType>();

template <ELogVerbosity::Type Verbosity, CDerivedFrom<FLogCategoryBase> CategoryType>
UE_REWRITE bool IsLogActive(const CategoryType& Category)
{
	if constexpr (bIsFatal<Verbosity>)
	{
		return true;
	}
	else if constexpr (bIsVerbosityCompiledInForCategory<Verbosity, CategoryType>)
	{
		return !Category.IsSuppressed(Verbosity);
	}
	else
	{
		return false;
	}
}

#if NO_LOGGING
CORE_API extern FLogCategory<ELogVerbosity::Fatal, ELogVerbosity::Fatal> LogFatal;
#endif

} // UE::Logging::Private

namespace UE::Logging
{

/**
 * Dynamic printf-style logging API. Use the UE_LOGF or UE_LOGFMT families of macros when possible.
 *
 * See UE::DispatchDynamicLogRecord for dynamic structured logging.
 */
template <typename... ArgTypes>
UE_REWRITE void DynamicLog(const ANSICHAR* File, int32 Line, const FLogCategoryBase& Category, ELogVerbosity::Type Verbosity, void* ProgramCounter, UE::Core::TCheckedFormatString<ANSICHAR, ArgTypes...> Format, ArgTypes... Args)
{
	Private::DynamicBasicLog(File, Line, &Category, Category.GetCategoryName(), Verbosity, ProgramCounter, (const UTF8CHAR*)Format.FormatString, Args...);
}
template <typename... ArgTypes>
UE_REWRITE void DynamicLog(const ANSICHAR* File, int32 Line, const FLogCategoryBase& Category, ELogVerbosity::Type Verbosity, void* ProgramCounter, UE::Core::TCheckedFormatString<UTF8CHAR, ArgTypes...> Format, ArgTypes... Args)
{
	Private::DynamicBasicLog(File, Line, &Category, Category.GetCategoryName(), Verbosity, ProgramCounter, Format.FormatString, Args...);
}
template <typename... ArgTypes>
UE_REWRITE void DynamicLog(const ANSICHAR* File, int32 Line, const FLogCategoryName& Category, ELogVerbosity::Type Verbosity, void* ProgramCounter, UE::Core::TCheckedFormatString<ANSICHAR, ArgTypes...> Format, ArgTypes... Args)
{
	Private::DynamicBasicLog(File, Line, nullptr, Category, Verbosity, ProgramCounter, (const UTF8CHAR*)Format.FormatString, Args...);
}
template <typename... ArgTypes>
UE_REWRITE void DynamicLog(const ANSICHAR* File, int32 Line, const FLogCategoryName& Category, ELogVerbosity::Type Verbosity, void* ProgramCounter, UE::Core::TCheckedFormatString<UTF8CHAR, ArgTypes...> Format, ArgTypes... Args)
{
	Private::DynamicBasicLog(File, Line, nullptr, Category, Verbosity, ProgramCounter, Format.FormatString, Args...);
}

/**
 * Dynamic vprintf-style logging API. Use the UE_LOGF or UE_LOGFMT families of macros when possible.
 *
 * See UE::DispatchDynamicLogRecord for dynamic structured logging.
 */
template <CCompatibleCharType<UTF8CHAR> FormatCharType>
UE_REWRITE void DynamicLogV(const ANSICHAR* File, int32 Line, const FLogCategoryBase& Category, ELogVerbosity::Type Verbosity, void* ProgramCounter, const FormatCharType* Format, va_list Args)
{
	Private::DynamicBasicLogV(File, Line, &Category, Category.GetCategoryName(), Verbosity, ProgramCounter, (const UTF8CHAR*)Format, Args);
}
template <CCompatibleCharType<UTF8CHAR> FormatCharType>
UE_REWRITE void DynamicLogV(const ANSICHAR* File, int32 Line, const FLogCategoryName& Category, ELogVerbosity::Type Verbosity, void* ProgramCounter, const FormatCharType* Format, va_list Args)
{
	Private::DynamicBasicLogV(File, Line, nullptr, Category, Verbosity, ProgramCounter, (const UTF8CHAR*)Format, Args);
}

} // UE::Logging

/**
 * A macro that logs a formatted message if the log category is active at the requested verbosity level.
 *
 * @param CategoryName   Name of the log category as provided to DEFINE_LOG_CATEGORY.
 * @param Verbosity      Verbosity level of this message. See ELogVerbosity.
 * @param Format         Format string literal in the style of printf. Specify as "..." or UTF8TEXT("...")
 */
#define UE_LOGF(CategoryName, Verbosity, Format, ...) \
{ \
	static_assert(::TIsArrayOrRefOfTypeByPredicate<decltype(Format), ::TIsCharEncodingCompatibleWithUTF8CHAR>::Value, "Formatting string must be a UTF8CHAR or ANSICHAR array."); \
	UE_PRIVATE_LOG(UE_EMPTY, CategoryName, Verbosity, Format, ##__VA_ARGS__) \
}

/**
 * A macro that conditionally logs a formatted message if the log category is active at the requested verbosity level.
 *
 * @note The condition is not evaluated unless the log category is active at the requested verbosity level.
 *
 * @param Condition      Condition that must evaluate to true in order for the message to be logged.
 * @param CategoryName   Name of the log category as provided to DEFINE_LOG_CATEGORY.
 * @param Verbosity      Verbosity level of this message. See ELogVerbosity.
 * @param Format         Format string literal in the style of printf. Specify as "..." or UTF8TEXT("...")
 */
#define UE_CLOGF(Condition, CategoryName, Verbosity, Format, ...) \
{ \
	static_assert(::TIsArrayOrRefOfTypeByPredicate<decltype(Format), ::TIsCharEncodingCompatibleWithUTF8CHAR>::Value, "Formatting string must be a UTF8CHAR or ANSICHAR array."); \
	UE_PRIVATE_LOG(if (Condition), CategoryName, Verbosity, Format, ##__VA_ARGS__) \
}

/**
 * A macro that logs a formatted message if the log category is active at the requested verbosity level.
 *
 * Use this in place of UE_LOGF when the log category is only available by reference.
 *
 * @param CategoryRef    Reference to the log category to log to.
 * @param Verbosity      Verbosity level of this message. See ELogVerbosity.
 * @param Format         Format string literal in the style of printf. Specify as "..." or UTF8TEXT("...")
 */
#define UE_LOGF_REF(CategoryRef, Verbosity, Format, ...) \
{ \
	static_assert(::TIsArrayOrRefOfTypeByPredicate<decltype(Format), ::TIsCharEncodingCompatibleWithUTF8CHAR>::Value, "Formatting string must be a UTF8CHAR or ANSICHAR array."); \
	UE_VALIDATE_FORMAT_STRING(Format, ##__VA_ARGS__); \
	if constexpr (::UE::Logging::Private::bIsVerbosityCompiledInForCategory<::ELogVerbosity::Verbosity, std::remove_reference_t<decltype(UE_PRIVATE_LOG_CATEGORY(CategoryRef))>>) \
	{ \
		if constexpr (::UE::Logging::Private::bIsFatal<::ELogVerbosity::Verbosity>) \
		{ \
			::UE::Logging::DynamicLog(UE_PRIVATE_LOG_REF_SOURCE_LOCATION, UE_PRIVATE_LOG_CATEGORY(CategoryRef), ::ELogVerbosity::Verbosity, /*ProgramCounter*/ nullptr, Format, ##__VA_ARGS__); \
			CA_ASSUME(false); \
		} \
		else if (::UE::Logging::Private::IsLogActive<::ELogVerbosity::Verbosity>(UE_PRIVATE_LOG_CATEGORY(CategoryRef))) \
		{ \
			::UE::Logging::DynamicLog(UE_PRIVATE_LOG_REF_SOURCE_LOCATION, UE_PRIVATE_LOG_CATEGORY(CategoryRef), ::ELogVerbosity::Verbosity, /*ProgramCounter*/ nullptr, Format, ##__VA_ARGS__); \
		} \
	} \
}

/** Private macro used to implement the public log macros. DO NOT CALL DIRECTLY! */
#define UE_PRIVATE_LOG(Condition, Category, Verbosity, Format, ...) \
{ \
	UE_VALIDATE_FORMAT_STRING(Format, ##__VA_ARGS__); \
	if constexpr (::UE::Logging::Private::bIsVerbosityCompiledInForCategory<::ELogVerbosity::Verbosity, decltype(UE_PRIVATE_LOG_CATEGORY(Category))>) \
	{ \
		UE_IF(UE_PRIVATE_LOG_USE_STATIC_RECORD, static const constinit, constexpr) ::UE::Logging::Private::FStaticBasicLogRecord \
			LOG_Static(::UE::Logging::Private::FStaticBasicLogRecord{{Format} UE_PRIVATE_LOG_RECORD_SOURCE_LOCATION UE_PRIVATE_LOG_RECORD_TRACE_ID}); \
		if constexpr (::UE::Logging::Private::bIsFatal<::ELogVerbosity::Verbosity>) \
		{ \
			Condition \
			{ \
				::UE::Logging::Private::BasicFatalLog(LOG_Static, &UE_PRIVATE_LOG_CATEGORY(Category), ##__VA_ARGS__); \
				CA_ASSUME(false); \
			} \
		} \
		else if (::UE::Logging::Private::IsLogActive<::ELogVerbosity::Verbosity>(UE_PRIVATE_LOG_CATEGORY(Category))) \
		{ \
			Condition \
			{ \
				::UE::Logging::Private::BasicLog<::ELogVerbosity::Verbosity>(LOG_Static, &UE_PRIVATE_LOG_CATEGORY(Category), ##__VA_ARGS__); \
			} \
		} \
	} \
}

/**
 * A predicate that returns true if the log category is active at the requested verbosity level.
 *
 * @param CategoryName   Name of the log category as provided to DEFINE_LOG_CATEGORY.
 * @param Verbosity      Verbosity level to test against. See ELogVerbosity.
 */
#define UE_LOG_ACTIVE(CategoryName, Verbosity) ::UE::Logging::Private::IsLogActive<::ELogVerbosity::Verbosity>(UE_PRIVATE_LOG_CATEGORY(CategoryName))

/**
 * A macro that executes code within a scope if the log category is active at the requested verbosity level.
 *
 * Within the scope of the execution, the default category and verbosity is set up for the low level logging functions.
 *
 * @param CategoryName   Name of the log category as provided to DEFINE_LOG_CATEGORY.
 * @param Verbosity      Verbosity level to test against. See ELogVerbosity.
 * @param ExecuteIfUnsuppressed   Code to execute if the category is active at the requested verbosity level.
 */
#define UE_SUPPRESS(CategoryName, Verbosity, ExecuteIfUnsuppressed) \
{ \
	if constexpr (::UE::Logging::Private::bIsVerbosityCompiledInForCategory<::ELogVerbosity::Verbosity, std::remove_reference_t<decltype(UE_PRIVATE_LOG_CATEGORY(CategoryName))>>) \
	{ \
		if (::UE::Logging::Private::IsLogActive<::ELogVerbosity::Verbosity>(UE_PRIVATE_LOG_CATEGORY(CategoryName))) \
		{ \
			::FScopedCategoryAndVerbosityOverride TEMP__##CategoryName(UE_PRIVATE_LOG_CATEGORY(CategoryName).GetCategoryName(), ::ELogVerbosity::Type(::ELogVerbosity::Verbosity & ::ELogVerbosity::VerbosityMask)); \
			ExecuteIfUnsuppressed; \
			UE_PRIVATE_LOG_CATEGORY(CategoryName).PostTrigger(::ELogVerbosity::Verbosity); \
		} \
	} \
}

#if !NO_LOGGING
	#define UE_GET_LOG_VERBOSITY(CategoryName)            CategoryName.GetVerbosity()
	#define UE_SET_LOG_VERBOSITY(CategoryName, Verbosity) CategoryName.SetVerbosity(::ELogVerbosity::Verbosity);
#else
	#define UE_GET_LOG_VERBOSITY(...) (::ELogVerbosity::NoLogging)
	#define UE_SET_LOG_VERBOSITY(...)
#endif

#if !NO_LOGGING
	#define UE_PRIVATE_LOG_CATEGORY(CategoryName) CategoryName
#else
	#define UE_PRIVATE_LOG_CATEGORY(CategoryName) ::UE::Logging::Private::LogFatal
#endif

#if UE_LOG_INCLUDE_SOURCE_LOCATION
	#define UE_PRIVATE_LOG_SOURCE_LOCATION_PREFIX_OR(Prefix, Else) Prefix __builtin_FILE(), __builtin_LINE()
#else
	#define UE_PRIVATE_LOG_SOURCE_LOCATION_PREFIX_OR(Prefix, Else) Else
#endif

#define UE_PRIVATE_LOG_RECORD_SOURCE_LOCATION UE_PRIVATE_LOG_SOURCE_LOCATION_PREFIX_OR(UE_COMMA, UE_EMPTY)
#define UE_PRIVATE_LOG_REF_SOURCE_LOCATION UE_PRIVATE_LOG_SOURCE_LOCATION_PREFIX_OR(, UE_COMMA_SEPARATED(nullptr, 0))

#if LOGTRACE_ENABLED
	#define UE_PRIVATE_LOG_RECORD_TRACE_ID , 0
#else
	#define UE_PRIVATE_LOG_RECORD_TRACE_ID
#endif

// Deprecated API

#define UE_LOG(CategoryName, Verbosity, Format, ...) \
{ \
	static_assert(::TIsArrayOrRefOfTypeByPredicate<decltype(Format), ::TIsCharEncodingCompatibleWithTCHAR>::Value, "Formatting string must be a TCHAR array."); \
	::UE::Logging::Private::DeprecatedLog(); \
	UE_LOGF(CategoryName, Verbosity, "%ls", *FString::Printf(Format, ##__VA_ARGS__)); \
}

#define UE_CLOG(Condition, CategoryName, Verbosity, Format, ...) \
{ \
	static_assert(::TIsArrayOrRefOfTypeByPredicate<decltype(Format), ::TIsCharEncodingCompatibleWithTCHAR>::Value, "Formatting string must be a TCHAR array."); \
	::UE::Logging::Private::DeprecatedCLog(); \
	UE_CLOGF(Condition, CategoryName, Verbosity, "%ls", *FString::Printf(Format, ##__VA_ARGS__)); \
}

#define UE_LOG_REF(CategoryRef, Verbosity, Format, ...) UE_DEPRECATED_MACRO(6.0, "Use UE_LOGF_REF in place of UE_LOG_REF. Change %s to %ls, %hs to %s, %S to %s.") \
{ \
	static_assert(::TIsArrayOrRefOfTypeByPredicate<decltype(Format), ::TIsCharEncodingCompatibleWithTCHAR>::Value, "Formatting string must be a TCHAR array."); \
	UE_LOGF_REF(CategoryRef, Verbosity, "%ls", *FString::Printf(Format, ##__VA_ARGS__)); \
}

#define UE_LOG_CLINKAGE(CategoryName, Verbosity, Format, ...) UE_DEPRECATED_MACRO(6.0, "Use UE_LOGF in place of UE_LOG_CLINKAGE. Change %s to %ls, %hs to %s, %S to %s.") \
{ \
	static_assert(::TIsArrayOrRefOfTypeByPredicate<decltype(Format), ::TIsCharEncodingCompatibleWithTCHAR>::Value, "Formatting string must be a TCHAR array."); \
	UE_LOGF(CategoryName, Verbosity, "%ls", *FString::Printf(Format, ##__VA_ARGS__)); \
}

struct FMsg
{
	UE_DEPRECATED(6.0, "Use UE::Logging::DynamicLog.")
	CORE_API static void VARARGS Logf(const ANSICHAR* File, int32 Line, const FLogCategoryName& Category, ELogVerbosity::Type Verbosity, const TCHAR* Fmt, ...);

	UE_DEPRECATED(6.0, "Use UE::Logging::DynamicLogV.")
	CORE_API static void LogV(const ANSICHAR* File, int32 Line, const FLogCategoryName& Category, ELogVerbosity::Type Verbosity, const TCHAR* Fmt, va_list Args);

	UE_DEPRECATED(6.0, "Use FPlatformMisc::LowLevelOutputDebugString.")
	CORE_API static void SendNotificationString(const TCHAR* Message);

	UE_DEPRECATED(6.0, "Use FPlatformMisc::LowLevelOutputDebugStringf.")
	CORE_API static void VARARGS SendNotificationStringf(const TCHAR* Format, ...);
};

#if UE_ENABLE_INCLUDE_ORDER_DEPRECATED_IN_6_0
#define UE_PRIVATE_ALLOW_DEFINE_MATH_ENSURES
#include "Math/UnrealMathEnsures.inl"
#undef UE_PRIVATE_ALLOW_DEFINE_MATH_ENSURES
#include "Misc/AssertionMacros.h"
#include "Misc/VarArgs.h"
#include "Templates/EnableIf.h"
#include "Templates/IsValidVariadicFunctionArg.h"
#include "Traits/ElementType.h"
#endif
