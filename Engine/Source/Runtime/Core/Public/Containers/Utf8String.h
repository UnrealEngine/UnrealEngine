// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

// Include UnrealString.h.inl's includes before defining the macros, in case the macros 'poison' other headers or there are re-entrant includes.
#include "Containers/UnrealStringIncludes.h.inl" // IWYU pragma: export

// Enable small-string optimization for FUtf8String.  When enabled, FUtf8String can hold up to 14 characters inline without a heap allocation.
#ifndef UE_UTF8STRING_USE_SSO
#	define UE_UTF8STRING_USE_SSO 0
#endif

// Note that FUtf8String's Printf formatting type is not UTF8CHAR - even though the formatting string must be ANSI,
// the string still supports UTF8CHAR strings as arguments, e.g. FUtf8String::Printf("Name: %s", Utf8Name)
#define UE_STRING_CLASS                        FUtf8String
#define UE_STRING_CHARTYPE                     UTF8CHAR
#define UE_STRING_CHARTYPE_IS_TCHAR            0
#define UE_STRING_PRINTF_FMT_CHARTYPE          ANSICHAR
#define UE_STRING_PRINTF_FMT_CHARTYPE2         UTF8CHAR
#define UE_STRING_DEPRECATED(Version, Message) UE_DEPRECATED(Version, Message)
#if UE_UTF8STRING_USE_SSO
#	include "Containers/SmallStringStorage.h" // IWYU pragma: export
//	Second template argument is the inline buffer size in bytes: 16 => 14 inline chars with sizeof 16
//	When we use 16 bytes for SSO buffer, it will reduce max capacity of a single string to ~1GB as it uses 2 top bits for flags
//	Third argument is the string's allocator type, so MoveToArray() yields a TArray with a matching allocator.
#	define UE_STRING_STORAGE ::UE::Core::Private::TSmallStringStorage<UE_STRING_CHARTYPE, 16, UE_STRING_CLASS::AllocatorType>
#	define UE_STRING_STORAGE_IS_TARRAY 0
#else
#	define UE_STRING_STORAGE TArray<UE_STRING_CHARTYPE>
#	define UE_STRING_STORAGE_IS_TARRAY 1
#endif
	#include "Containers/UnrealString.h.inl" // IWYU pragma: export
#undef UE_STRING_STORAGE_IS_TARRAY
#undef UE_STRING_STORAGE
#undef UE_STRING_DEPRECATED
#undef UE_STRING_PRINTF_FMT_CHARTYPE2
#undef UE_STRING_PRINTF_FMT_CHARTYPE
#undef UE_STRING_CHARTYPE_IS_TCHAR
#undef UE_STRING_CHARTYPE
#undef UE_STRING_CLASS
