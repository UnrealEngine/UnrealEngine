// Copyright Epic Games, Inc. All Rights Reserved.

#include "ArtifactDownloadManagerCommon.h"

#include "Dom/JsonObject.h"
#include "GenericPlatform/GenericPlatformHttp.h"
#include "Interfaces/OnlineIdentityInterface.h"
#include "Modules/ModuleManager.h"
#include "OnlineSubsystem.h"
#include "Serialization/JsonReader.h"
#include "Serialization/JsonSerializer.h"

#if !PLATFORM_WINDOWS
#include <errno.h>
#endif

namespace UE::ArtifactDownloadManager
{
/** Only MakeOsError uses it. */
EArtifactOutcome OutcomeFromOsError(const uint32 OsError, const bool bHeldOpenMeansInUse)
{
#if PLATFORM_WINDOWS
	// ERROR_HANDLE_DISK_FULL, ERROR_DISK_FULL and ERROR_DISK_QUOTA_EXCEEDED.
	const bool bNoSpace = OsError == 39 || OsError == 112 || OsError == 1295;
	// ERROR_SHARING_VIOLATION and ERROR_LOCK_VIOLATION.
	const bool bHeldOpen = OsError == 32 || OsError == 33;
#else
	const bool bNoSpace = OsError == ENOSPC || OsError == EDQUOT;
	const bool bHeldOpen = OsError == EBUSY || OsError == ETXTBSY;
#endif
	if (bNoSpace)
	{
		return EArtifactOutcome::DiskFull;
	}
	return (bHeldOpen && bHeldOpenMeansInUse) ? EArtifactOutcome::TargetInUse : EArtifactOutcome::TargetNotWritable;
}

FArtifactError MakeArtifactError(const EArtifactOutcome Code, const FString& Detail, const int32 HttpStatus)
{
	FArtifactError Error;
	Error.Code = Code;
	Error.Detail = Detail;
	Error.HttpStatus = HttpStatus;
	return Error;
}

FArtifactError MakeOsError(const FString& What, const uint32 OsError, const bool bHeldOpenMeansInUse)
{
	return MakeArtifactError(OutcomeFromOsError(OsError, bHeldOpenMeansInUse), FString::Printf(TEXT("%s, OS error %u"), *What, OsError));
}

TSharedPtr<FJsonObject> ParseJsonObject(const FString& Text)
{
	TSharedPtr<FJsonObject> Object;
	const TSharedRef<TJsonReader<TCHAR>> Reader = TJsonReaderFactory<TCHAR>::Create(Text);
	if (!FJsonSerializer::Deserialize(Reader, Object))
	{
		Object.Reset();
	}
	return Object;
}

bool IsHttpsUrl(const FString& Url)
{
	return Url.StartsWith(TEXT("https://"), ESearchCase::IgnoreCase);
}

FString GetUrlOriginForLog(const FString& Url)
{
	// User info ends at the last @ before the path.
	FString HostAndPort = FGenericPlatformHttp::GetUrlDomainAndPort(Url);
	int32 At = INDEX_NONE;
	if (HostAndPort.FindLastChar(TEXT('@'), At))
	{
		HostAndPort.RightChopInline(At + 1);
	}
	const int32 SchemeEnd = Url.Find(TEXT("://"));
	return SchemeEnd == INDEX_NONE ? HostAndPort : Url.Left(SchemeEnd + 3) + HostAndPort;
}

TSharedPtr<IOnlineIdentity, ESPMode::ThreadSafe> GetOnlineIdentity()
{
	if (!FModuleManager::Get().IsModuleLoaded(TEXT("OnlineSubsystem")))
	{
		return nullptr;
	}

	const IOnlineSubsystem* OnlineSubsystem = IOnlineSubsystem::Get();
	return OnlineSubsystem ? OnlineSubsystem->GetIdentityInterface() : nullptr;
}

FString TokenFromOnlineSubsystem()
{
	const IOnlineIdentityPtr Identity = GetOnlineIdentity();
	return Identity.IsValid() ? Identity->GetAuthToken(0) : FString();
}
} // namespace UE::ArtifactDownloadManager
