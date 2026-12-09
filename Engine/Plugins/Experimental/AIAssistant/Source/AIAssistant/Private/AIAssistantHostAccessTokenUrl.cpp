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

		// The assistant service's host. Compiled in and not configurable: see IsHostAccessTokenUrl.
		constexpr FStringView ServiceHost = TEXTVIEW("dev.epicgames.com");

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
	}

	bool IsHostAccessTokenUrl(const FString& Url, const FString& MainUrl, bool bAllowMainUrlHost)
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
		return bAllowMainUrlHost && SplitSecureUrl(MainUrl, MainAuthority, MainPath)
			&& Authority.Equals(MainAuthority, ESearchCase::IgnoreCase);
	}
}
