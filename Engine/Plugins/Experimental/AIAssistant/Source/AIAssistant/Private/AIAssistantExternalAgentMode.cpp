// Copyright Epic Games, Inc. All Rights Reserved.

#include "AIAssistantExternalAgentMode.h"

#include "Containers/Array.h"
#include "Containers/StringConv.h"
#include "Math/UnrealMathUtility.h"
#include "Misc/Char.h"
#include "Misc/Optional.h"
#include "Misc/Parse.h"
#include "PlatformHttp.h"

#include "AIAssistantConfig.h"

namespace UE::AIAssistant
{
	namespace
	{
		// Decode as URLSearchParams does, where only "%" followed by two hex digits is an escape.
		// FGenericPlatformHttp::UrlDecode also expands "%uXXXX", which the page does not. Leave "+"
		// as it is, because no name or value compared here contains a space.
		FString DecodeQueryComponent(const FString& Encoded)
		{
			const FTCHARToUTF8 Utf8(*Encoded, Encoded.Len());
			const UTF8CHAR* Chars = reinterpret_cast<const UTF8CHAR*>(Utf8.Get());
			TArray<UTF8CHAR> Decoded;
			for (int32 Index = 0; Index < Utf8.Length(); ++Index)
			{
				const UTF8CHAR Char = Chars[Index];
				if (Char == '%' && Index + 2 < Utf8.Length() &&
					FChar::IsHexDigit(static_cast<TCHAR>(Chars[Index + 1])) &&
					FChar::IsHexDigit(static_cast<TCHAR>(Chars[Index + 2])))
				{
					Decoded.Add(static_cast<UTF8CHAR>(
						(FParse::HexDigit(static_cast<TCHAR>(Chars[Index + 1])) << 4) |
						FParse::HexDigit(static_cast<TCHAR>(Chars[Index + 2]))));
					Index += 2;
				}
				else
				{
					Decoded.Add(Char);
				}
			}
			return FString::ConstructFromPtrSize(Decoded.GetData(), Decoded.Num());
		}

		// Match decoded names case-sensitively and ignore fragments, as URLSearchParams does.
		// FGenericPlatformHttp::GetUrlParameter ignores name case and can read inside a fragment.
		TOptional<FString> FindQueryParameter(const FString& Url, const FString& Name)
		{
			FString BeforeFragment;
			if (!Url.Split(TEXT("#"), &BeforeFragment, nullptr))
			{
				BeforeFragment = Url;
			}
			FString Query;
			if (!BeforeFragment.Split(TEXT("?"), nullptr, &Query))
			{
				return {};
			}
			TArray<FString> Parts;
			Query.ParseIntoArray(Parts, TEXT("&"));
			for (const FString& Part : Parts)
			{
				FString EncodedName = Part;
				FString EncodedValue;
				(void)Part.Split(TEXT("="), &EncodedName, &EncodedValue);
				if (DecodeQueryComponent(EncodedName).Equals(Name, ESearchCase::CaseSensitive))
				{
					return DecodeQueryComponent(EncodedValue);
				}
			}
			return {};
		}

		FString WithoutQueryOrFragment(const FString& Url)
		{
			int32 End = Url.Len();
			for (const TCHAR Delimiter : {TEXT('?'), TEXT('#')})
			{
				int32 Index = INDEX_NONE;
				if (Url.FindChar(Delimiter, Index))
				{
					End = FMath::Min(End, Index);
				}
			}
			return Url.Left(End);
		}

		// The page router can omit the directory's trailing slash.
		bool IsInsideMainPageDirectory(const FString& MainUrl, const FString& Url)
		{
			const FString MainPath = FPlatformHttp::GetUrlPath(MainUrl);
			int32 LastSlash = INDEX_NONE;
			(void)MainPath.FindLastChar(TEXT('/'), LastSlash);
			const FString Directory = MainPath.Left(LastSlash + 1);
			const FString Path = FPlatformHttp::GetUrlPath(Url);
			// A server can decode these characters and resolve the path outside the directory.
			for (const TCHAR* Encoded : {TEXT("%2e"), TEXT("%2f"), TEXT("%5c")})
			{
				if (Path.Contains(Encoded, ESearchCase::IgnoreCase))
				{
					return false;
				}
			}
			return Path.StartsWith(Directory, ESearchCase::CaseSensitive)
				|| (Path + TEXT("/")).Equals(Directory, ESearchCase::CaseSensitive);
		}
	}

	const FString ExternalAgentModeUrlParameter(TEXT("externalAgent"));

	bool IsExternalAgentModeRequested(const FString& MainUrl)
	{
		const TOptional<FString> Value = FindQueryParameter(MainUrl, ExternalAgentModeUrlParameter);
		if (!Value.IsSet())
		{
			return false;
		}
		return Value.GetValue() != TEXT("0") && !Value.GetValue().Equals(
			TEXT("false"), ESearchCase::IgnoreCase);
	}

	bool IsAgentProcessHostEnabled(const FConfig& Config)
	{
		return IsExternalAgentModeRequested(Config.MainUrl) && Config.Agent.IsSet();
	}

	EMainFrameNavigation GetMainFrameNavigation(const FConfig& Config, const FString& Url)
	{
		if (!IsAgentProcessHostEnabled(Config))
		{
			return EMainFrameNavigation::Allow;
		}
		// Compare scheme and authority as written, ignoring case. Equivalent spellings such as
		// an explicit default port can differ, causing the link to open in the system browser.
		const FString MainUrlBase = FPlatformHttp::GetUrlBase(Config.MainUrl);
		bool bSameSite =
			FPlatformHttp::GetUrlBase(Url).Equals(MainUrlBase, ESearchCase::IgnoreCase);
		// A site can serve pages that other people write, so allow only the main page's directory.
		// Outside the web, a URL's authority such as file://localhost spans a whole file system,
		// so allow only the main page itself.
		if (bSameSite && FPlatformHttp::IsSecureProtocol(Config.MainUrl).IsSet())
		{
			bSameSite = IsInsideMainPageDirectory(Config.MainUrl, Url);
		}
		else if (bSameSite)
		{
			bSameSite = WithoutQueryOrFragment(Url).Equals(
				WithoutQueryOrFragment(Config.MainUrl), ESearchCase::IgnoreCase);
		}
		if (bSameSite || Url == TEXT("about:blank"))
		{
			return EMainFrameNavigation::Allow;
		}
		// Limit external launches to web and mail links. Other schemes can invoke custom handlers.
		for (const TCHAR* Scheme : {TEXT("http:"), TEXT("https:"), TEXT("mailto:")})
		{
			if (Url.StartsWith(Scheme, ESearchCase::IgnoreCase))
			{
				return EMainFrameNavigation::OpenInSystemBrowser;
			}
		}
		return EMainFrameNavigation::Refuse;
	}
}
