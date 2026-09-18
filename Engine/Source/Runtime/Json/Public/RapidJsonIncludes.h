// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "HAL/Platform.h"
#include "HAL/UnrealMemory.h" // IWYU pragma: keep for the disabled RAPIDJSON_MALLOC block below
#include "Misc/AssertionMacros.h"
#include "Misc/CoreMiscDefines.h" // IWYU pragma: keep for USING_CODE_ANALYSIS

#if defined(_MSC_VER) && USING_CODE_ANALYSIS
#pragma warning(push)
#pragma warning(disable : 6282) // Incorrect operator: Assignment of constant in Boolean context. Consider using '==' instead
#pragma warning(disable : 6313) // Incorrect operator: Zero-valued flag cannot be tested with bitwise-and. Use an equality test to check for zero-valued flags
#endif

THIRD_PARTY_INCLUDES_START
#ifndef RAPIDJSON_ASSERT
#define RAPIDJSON_ASSERT(x) check(x)
#endif

#ifndef RAPIDJSON_ERROR_CHARTYPE
#define RAPIDJSON_ERROR_CHARTYPE TCHAR
#endif

#ifndef RAPIDJSON_ERROR_STRING
#define RAPIDJSON_ERROR_STRING(x) TEXT(x)
#endif

// TODO: these cannot be enabled without all includes of rapidjson/document.h being re-directed to RapidJsonIncludes.h
// which will require fixup in uLangJSON

#if 0 
#ifndef RAPIDJSON_MALLOC
#define RAPIDJSON_MALLOC FMemory::Malloc
#endif

#ifndef RAPIDJSON_REALLOC
#define RAPIDJSON_REALLOC FMemory::Realloc
#endif

#ifndef RAPIDJSON_FREE
#define RAPIDJSON_FREE FMemory::Free
#endif
#endif

#if PLATFORM_LITTLE_ENDIAN
#define RAPIDJSON_ENDIAN RAPIDJSON_LITTLEENDIAN
#else
#define RAPIDJSON_ENDIAN RAPIDJSON_BIGENDIAN
#endif

#if PLATFORM_CPU_ARM_FAMILY
#define RAPIDJSON_NEON
#elif PLATFORM_CPU_X86_FAMILY
#define RAPIDJSON_SSE42
#endif

// This header declares nothing and uses nothing from rapidjson, so every include below is
// unused as far as IWYU is concerned. Providing them, configured by the macros above, is the
// entire point of the file, hence the pragmas. ue_mapping.imp additionally maps rapidjson/* to
// this header so that users are pointed here rather than at the raw headers.
#include "rapidjson/rapidjson.h" // IWYU pragma: keep for users of this wrapper
#include "rapidjson/document.h" // IWYU pragma: keep for users of this wrapper
#include "rapidjson/encodings.h" // IWYU pragma: keep for users of this wrapper
#include "rapidjson/writer.h" // IWYU pragma: keep for users of this wrapper
#include "rapidjson/prettywriter.h" // IWYU pragma: keep for users of this wrapper
#include "rapidjson/stringbuffer.h" // IWYU pragma: keep for users of this wrapper
#include "rapidjson/schema.h" // IWYU pragma: keep for users of this wrapper
// just for non-user facing logging purposes use the English error descriptions
#include "rapidjson/error/en.h" // IWYU pragma: keep for users of this wrapper
THIRD_PARTY_INCLUDES_END

#if defined(_MSC_VER) && USING_CODE_ANALYSIS
#pragma warning(pop)
#endif

