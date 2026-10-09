// Copyright Epic Games, Inc. All Rights Reserved.

#include "FabSettings.h"

#include "Algo/AllOf.h"
#include "FabAuthentication.h"
#include "FabBrowser.h"
#include "Misc/Char.h"
#include "Misc/Paths.h"
#include "UObject/UnrealType.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(FabSettings)

namespace
{
	/** Characters in the "://" that separates a url's scheme from its authority. */
	constexpr int32 SchemeSeparatorLength = 3;

	/**
	 * The scheme and authority of a url, with any path discarded. Empty if there is no scheme.
	 *
	 * CustomUrl is a page address and carries the route the browser opens - the local setup points
	 * it at .../plugins/ue5 - while the REST paths are rooted at the origin. Appending an API path
	 * to the configured value verbatim would ask for /plugins/ue5/p/agents/..., which is not a
	 * route, so the path has to come off before a native client can use it as a host.
	 */
	FString GetUrlOrigin(const FString& Url)
	{
		const FString Trimmed = Url.TrimStartAndEnd();

		// The scheme has to open the value. A "://" after anything but scheme characters belongs
		// to a path or a query - "localhost:3000/a?next=http://x" has no scheme of its own.
		const int32 SchemeEnd = Trimmed.Find(TEXT("://"), ESearchCase::CaseSensitive);
		const bool bHasScheme = SchemeEnd > 0
			&& FChar::IsAlpha(Trimmed[0])
			&& Algo::AllOf(Trimmed.Left(SchemeEnd), [](TCHAR Char)
			{
				return FChar::IsAlnum(Char) || Char == TEXT('+') || Char == TEXT('-') || Char == TEXT('.');
			});

		if (!bHasScheme)
		{
			// No scheme means this is not something a request can be issued against. Reported as
			// absent rather than guessed at, so the caller's "no host configured" message stands.
			return FString();
		}

		// The authority ends at whichever of a path, a query or a fragment comes first, so that
		// "http://localhost:3000?env=dev" does not leave its query in the host.
		const int32 AuthorityStart = SchemeEnd + SchemeSeparatorLength;
		int32 AuthorityEnd = AuthorityStart;
		while (AuthorityEnd < Trimmed.Len()
			&& Trimmed[AuthorityEnd] != TEXT('/')
			&& Trimmed[AuthorityEnd] != TEXT('?')
			&& Trimmed[AuthorityEnd] != TEXT('#'))
		{
			++AuthorityEnd;
		}

		// "https://" or "https:///plugins/ue5" names no host, and is reported as absent for the same
		// reason as a missing scheme.
		if (AuthorityEnd == AuthorityStart)
		{
			return FString();
		}

		return Trimmed.Left(AuthorityEnd);
	}
}

UFabSettings::UFabSettings()
{
	#if WITH_EDITOR
	for (TFieldIterator<FProperty> It(GetClass()); It; ++It)
	{
		FProperty* Property = *It;
		if (Property && Property->GetMetaData(TEXT("DevOnly")).ToBool())
		{
			Property->SetMetaData(TEXT("Category"), TEXT("HiddenProperties"));
		}
	}
	#endif
}

void UFabSettings::PostEditChangeProperty(struct FPropertyChangedEvent& PropertyChangedEvent)
{
	Super::PostEditChangeProperty(PropertyChangedEvent);
	if (PropertyChangedEvent.ChangeType != EPropertyChangeType::Interactive)
	{
		if (PropertyChangedEvent.GetMemberPropertyName() == GET_MEMBER_NAME_CHECKED(UFabSettings, CacheDirectoryPath))
		{
			if (!FPaths::DirectoryExists(CacheDirectoryPath.Path) || FPaths::IsRelative(CacheDirectoryPath.Path))
			{
				CacheDirectoryPath = FDirectoryPath { FPlatformProcess::UserTempDir() / FString("FabLibrary") };
			}
		}
		
		SaveConfig();
		
		if (PropertyChangedEvent.GetMemberPropertyName() == GET_MEMBER_NAME_CHECKED(UFabSettings, Environment))
		{
			ApplyEnvironmentChange();
		}
		else if (PropertyChangedEvent.GetMemberPropertyName() == GET_MEMBER_NAME_CHECKED(UFabSettings, CustomUrl))
		{
			if (Environment == EFabEnvironment::CustomUrl)
			{
				FFabBrowser::OpenURL();
			}
		}
	}
}

bool UFabSettings::SetEnvironment(EFabEnvironment NewEnvironment)
{
	if (NewEnvironment == Environment)
	{
		return false;
	}

	Environment = NewEnvironment;
	SaveConfig();
	ApplyEnvironmentChange();
	return true;
}

void UFabSettings::ApplyEnvironmentChange()
{
	// Where the module never set EOS up - Emporium editors and commandlets - there is nothing to
	// sign out of, and nothing at shutdown would release a platform created here. The API host has
	// already moved; the sign-in follows at the next startup that does set EOS up. Where the
	// platform failed to create, the code below retries it and reopens the Fab tab.
	if (!FabAuthentication::IsSignInEnabled())
	{
		return;
	}

	// Replaced at once rather than after the sign-out, which keeps the old platform alive until its
	// logout and delete have run. Waiting would leave the API host already on the new environment
	// while the old session's token was still the one handed out.
	FabAuthentication::DeletePersistentAuth();
	FabAuthentication::Init();
	if (Environment != EFabEnvironment::CustomUrl)
	{
		FFabBrowser::OpenURL();
	}
}

FString UFabSettings::GetUrlFromEnvironment() const
{
	switch (Environment)
	{
	default:
		// fall through
	case EFabEnvironment::Prod:
		// The bare domain, deliberately. This is the browser origin, and FFabBrowser's URL
		// matching is built around it - GetMatchingFabBaseUrl adds the www itself and so double
		// prefixes any base that already carries one. It is also the CEF cookie origin, so
		// changing it would orphan the cookies already set on fab.com. The REST paths need the
		// www host instead: see GetApiUrlFromEnvironment.
		return TEXT("https://fab.com");
	case EFabEnvironment::Gamedev:
		return TEXT("https://fab-public.cceb.dev.use1a.on.epicgames.com");
	case EFabEnvironment::Test:
		return TEXT("https://fab.daec.live.use1a.on.epicgames.com");
	case EFabEnvironment::CustomUrl:
		return FString();
	}
}

FString UFabSettings::GetApiUrlFromEnvironment() const
{
	switch (Environment)
	{
	default:
		// fall through
	case EFabEnvironment::Prod:
		// Must be the www host. The REST paths are not routed on the bare domain at all - they
		// return 404 with no redirect, before authentication is even considered. Browser
		// navigation is unaffected either way, because fab.com redirects HTML requests.
		return TEXT("https://www.fab.com");
	case EFabEnvironment::Gamedev:
		return TEXT("https://www.fab-public.cceb.dev.use1a.on.epicgames.com");
	case EFabEnvironment::Test:
		// Test serves the API from the same host the browser uses.
		return GetUrlFromEnvironment();
	case EFabEnvironment::CustomUrl:
		// Read from CustomUrl rather than from GetUrlFromEnvironment(), which reports nothing for
		// this environment because FFabBrowser handles it separately. A native client has no such
		// special case, so without this it would issue requests against an empty host.
		return GetUrlOrigin(CustomUrl);
	}
}
