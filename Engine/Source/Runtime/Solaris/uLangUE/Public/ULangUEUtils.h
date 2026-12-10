// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.
#pragma once

#include "CoreMinimal.h"
#include "Containers/StringConv.h"
#include "Containers/StringView.h"
#include "Containers/Utf8String.h"
#include "AutoRTFM.h"

#include "uLang/Common/Text/UTF8String.h"
#include "uLang/Common/Text/Symbol.h"
#include "uLang/Common/Text/TextRange.h"

class FULangConversionUtils
{
public:

	//=== String conversions from UE to uLang ===
	
	static inline uLang::CUTF8String FStringToULangStr(const FString& String)
	{
		// Use the known byte length so that the scan for null terminator is not needed with each conversion
		FTCHARToUTF8 UFT8String(*String, String.Len());
		const uLang::UTF8Char* UTF8CStr = (const uLang::UTF8Char*)UFT8String.Get();
		return uLang::CUTF8String(uLang::CUTF8StringView(UTF8CStr, UTF8CStr + UFT8String.Length()));
	}

	static inline uLang::CUTF8String FUtf8StringToULangStr(const FUtf8String& String)
	{
		return FUtf8StringViewToULangString(FUtf8StringView(*String, String.Len()));
	}

	static inline uLang::CUTF8String TCharToULangStr(const TCHAR* Text)
	{
		FTCHARToUTF8 UFT8String(Text);
		const uLang::UTF8Char* UTF8CStr = (const uLang::UTF8Char*)UFT8String.Get();
		return uLang::CUTF8String(uLang::CUTF8StringView(UTF8CStr, UTF8CStr + UFT8String.Length()));
	}

	static inline uLang::CUTF8String FNameToULangStr(const FName& NameId)
	{
		return FUtf8StringViewToULangString(WriteToUtf8String<FName::StringBufferSize>(NameId).ToView());
	}

	static inline uLang::CUTF8StringView FUtf8StringViewToULangStringView(const FUtf8StringView& StringView)
	{
		return uLang::CUTF8StringView((const uLang::UTF8Char*)StringView.GetData(), (const uLang::UTF8Char*)StringView.GetData() + StringView.Len());
	}

	static inline uLang::CUTF8String FUtf8StringViewToULangString(const FUtf8StringView& StringView)
	{
		return FUtf8StringViewToULangStringView(StringView);
	}

	//=== String conversions from uLang to UE ===

	static inline FString ULangStrToFString(const uLang::CUTF8StringView& ULangStringView)
	{
		const auto Converted = StringCast<TCHAR>(reinterpret_cast<const UTF8CHAR*>(ULangStringView.Data()), ULangStringView.ByteLen());
		return FString::ConstructFromPtrSize(Converted.Get(), Converted.Length());
	}

	static inline FUtf8String ULangStrToFUtf8String(const uLang::CUTF8String& ULangString)
	{
		return FUtf8String::ConstructFromPtrSize(reinterpret_cast<const UTF8CHAR*>(ULangString.AsUTF8()), ULangString.ByteLen());
	}

	static inline FName ULangStrToFName(const uLang::CUTF8StringView& ULangStringView)
	{
		FName Result;
		UE_AUTORTFM_OPEN
		{
			const auto Converted = StringCast<TCHAR>(reinterpret_cast<const UTF8CHAR*>(ULangStringView.Data()), ULangStringView.ByteLen());
			Result = FName(Converted.Length(), Converted.Get());
		};
		return Result;
	}

	static inline FUtf8StringView ULangStringViewToFUtf8StringView(const uLang::CUTF8StringView& ULangStringView)
	{
		return FUtf8StringView((const UTF8CHAR*)ULangStringView.Data(), ULangStringView.ByteLen());
	}

	static inline FUtf8StringView ULangStrToFUtf8StringView(const uLang::CUTF8StringView& ULangStringView)
	{
		return ULangStringViewToFUtf8StringView(ULangStringView);
	}

	static FUtf8StringView ULangStrToFUtf8StringView(uLang::CUTF8String&& ULangString) = delete;
};

namespace uLang
{

/**
 * Helper function so STextPosition can be used in a TMap
 */
inline uint32 GetTypeHash(const STextPosition& TextPosition)
{
	return ::GetTypeHash(TextPosition._Row) ^ ::GetTypeHash(TextPosition._Column);
}

}
