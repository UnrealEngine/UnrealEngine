// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.
#include "AIAssistantHostAccessTokenUrl.h"

#include "Containers/StringView.h"
#include "CoreTypes.h"
#include "Misc/CString.h"

namespace UE::AIAssistant
{
	namespace HostAccessTokenUrlPrivate
	{
		constexpr FStringView SecureScheme = TEXTVIEW("https://");

		// The assistant service's host, which receives the token whatever main_url names.
		constexpr FStringView ServiceHost = TEXTVIEW("dev.epicgames.com");

		// The service's stage, review and local development hosts sit under this domain. Cloudflare
		// Access guards the deployed ones, so a user outside Epic's network cannot reach them.
		constexpr FStringView TestServiceDomainSuffix = TEXTVIEW(".edc-dev.net");

		// The service shares its host with other sites, which must not receive the token.
		constexpr FStringView EditorApiPath = TEXTVIEW("/editor/api/v1/assistant/");

		// Splits an https URL into its authority and what follows it. False for any other URL,
		// and for an authority with user information: the browser sends
		// https://dev.epicgames.com@example.com/ to example.com.
		bool SplitSecureUrl(FStringView Url, FStringView& OutAuthority, FStringView& OutPath)
		{
			if (!Url.StartsWith(SecureScheme, ESearchCase::IgnoreCase))
			{
				return false;
			}
			Url.RightChopInline(SecureScheme.Len());

			// The browser reads a backslash as a slash, so it ends the authority too.
			int32 AuthorityEnd = 0;
			while (AuthorityEnd < Url.Len() && Url[AuthorityEnd] != TEXT('/') && Url[AuthorityEnd] != TEXT('\\')
				&& Url[AuthorityEnd] != TEXT('?') && Url[AuthorityEnd] != TEXT('#'))
			{
				++AuthorityEnd;
			}
			OutAuthority = Url.Left(AuthorityEnd);
			OutPath = Url.RightChop(AuthorityEnd);

			int32 UserInformationEnd = INDEX_NONE;
			return !OutAuthority.IsEmpty() && !OutAuthority.FindChar(TEXT('@'), UserInformationEnd);
		}

		bool IsAsciiDigit(TCHAR Character)
		{
			return Character >= TEXT('0') && Character <= TEXT('9');
		}

		// Only ASCII letters, digits, hyphens and dots. Any other character could make the browser
		// read a different host than the one checked here: an embedded NUL ends the URL early when
		// it is handed to the browser as a C string.
		bool IsPlainHostName(FStringView Host)
		{
			if (Host.IsEmpty())
			{
				return false;
			}
			for (const TCHAR Character : Host)
			{
				const bool bIsLetter = (Character >= TEXT('a') && Character <= TEXT('z'))
					|| (Character >= TEXT('A') && Character <= TEXT('Z'));
				if (!bIsLetter && !IsAsciiDigit(Character) && Character != TEXT('-') && Character != TEXT('.'))
				{
					return false;
				}
			}
			return true;
		}

		// The browser writes a port in its shortest form and leaves the default port out of the URLs
		// it requests, so a main_url with leading zeros or 443 would not match the page or its requests.
		bool IsUsablePort(FStringView Port)
		{
			if (Port.IsEmpty() || Port.Len() > 5 || Port[0] == TEXT('0'))
			{
				return false;
			}
			int32 Value = 0;
			for (const TCHAR Character : Port)
			{
				if (!IsAsciiDigit(Character))
				{
					return false;
				}
				Value = Value * 10 + (Character - TEXT('0'));
			}
			return Value != 443 && Value <= 65535;
		}
	}

	bool IsTrustedMainUrl(const FString& MainUrl)
	{
		using namespace HostAccessTokenUrlPrivate;

		FStringView Authority;
		FStringView Path;
		if (!SplitSecureUrl(MainUrl, Authority, Path))
		{
			return false;
		}

		int32 PortStart = INDEX_NONE;
		const bool bHasPort = Authority.FindChar(TEXT(':'), PortStart);
		const FStringView Host = bHasPort ? Authority.Left(PortStart) : Authority;
		if (!IsPlainHostName(Host) || (bHasPort && !IsUsablePort(Authority.RightChop(PortStart + 1))))
		{
			return false;
		}
		if (Host.Equals(ServiceHost, ESearchCase::IgnoreCase))
		{
			return !bHasPort;
		}

		// A local development server listens on a port of its own, such as localhost.edc-dev.net:4202.
		return Host.Len() > TestServiceDomainSuffix.Len()
			&& Host.EndsWith(TestServiceDomainSuffix, ESearchCase::IgnoreCase);
	}

	bool IsHostAccessTokenUrl(const FString& Url, const FString& MainUrl)
	{
		using namespace HostAccessTokenUrlPrivate;

		FStringView Authority;
		FStringView Path;
		if (!SplitSecureUrl(Url, Authority, Path) || !Path.StartsWith(EditorApiPath, ESearchCase::CaseSensitive))
		{
			return false;
		}

		// The authority is compared as written, so a port is refused: the browser leaves the
		// default port out of the URLs it requests.
		if (Authority.Equals(ServiceHost, ESearchCase::IgnoreCase))
		{
			return true;
		}

		FStringView MainAuthority;
		FStringView MainPath;
		return SplitSecureUrl(MainUrl, MainAuthority, MainPath)
			&& Authority.Equals(MainAuthority, ESearchCase::IgnoreCase);
	}
}
