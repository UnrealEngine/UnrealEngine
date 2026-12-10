// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Containers/Utf8String.h"
#include "Containers/StringIncludes.cpp.inl"

#define UE_STRING_CLASS             FUtf8String
#define UE_STRING_CHARTYPE          UTF8CHAR
#define UE_STRING_CHARTYPE_IS_TCHAR 0
#if UE_UTF8STRING_USE_SSO
#	define UE_STRING_STORAGE		::UE::Core::Private::TSmallStringStorage<UTF8CHAR, 16, FUtf8String::AllocatorType>
#else
#	define UE_STRING_STORAGE		TArray<UE_STRING_CHARTYPE>
#endif
	#include "Containers/String.cpp.inl"
#undef UE_STRING_STORAGE
#undef UE_STRING_CHARTYPE_IS_TCHAR
#undef UE_STRING_CHARTYPE
#undef UE_STRING_CLASS
