// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Containers/Array.h"
#include "Containers/UnrealString.h"
#include "Delegates/Delegate.h"
#include "Misc/Optional.h"
#include "Templates/Function.h"
#include "Templates/SharedPointer.h"
#include "Templates/ValueOrError.h"

#include "ArtifactDownloaderCommon.h"
#include "ArtifactDownloaderTypes.h"

/** One file the service offers for an item. */
struct FArtifactFileInfo
{
	FString Version;
	int64 Size = 0;
	FString Sha256;
};

/** GET items/{id}. */
struct FArtifactItemInfo
{
	FString Id;

	/** Version of the first file labelled LIVE. Unset when none is. */
	TOptional<FString> LiveVersion;

	/** In the order the service lists them. */
	TArray<FArtifactFileInfo> Files;

	/** Ids only. Version and Text come from the agreement calls. */
	TArray<FArtifactAgreement> Agreements;
};

/** GET items/{id}/download-info. */
struct FArtifactLink
{
	/** The exact version the service picked. */
	FString Version;
	int64 Size = 0;
	FString Sha256;

	/** Signed URL. Never logged. */
	FString Url;
};

/** GET agreements/{id}/check. */
struct FArtifactAgreementCheck
{
	/** The current version on the service. */
	int32 Version = 0;

	/** True when the user has accepted that version. */
	bool bAccepted = false;
};

using FArtifactItemInfoResult = TValueOrError<FArtifactItemInfo, FArtifactError>;
using FArtifactLinkResult = TValueOrError<FArtifactLink, FArtifactError>;
using FArtifactAgreementResult = TValueOrError<FArtifactAgreement, FArtifactError>;
using FArtifactAgreementCheckResult = TValueOrError<FArtifactAgreementCheck, FArtifactError>;
using FArtifactAgreementAcceptResult = TValueOrError<void, FArtifactError>;

DECLARE_DELEGATE_OneParam(FOnArtifactItemInfo, const FArtifactItemInfoResult&);
DECLARE_DELEGATE_OneParam(FOnArtifactLink, const FArtifactLinkResult&);
DECLARE_DELEGATE_OneParam(FOnArtifactAgreement, const FArtifactAgreementResult&);
DECLARE_DELEGATE_OneParam(FOnArtifactAgreementCheck, const FArtifactAgreementCheckResult&);
DECLARE_DELEGATE_OneParam(FOnArtifactAgreementAccept, const FArtifactAgreementAcceptResult&);

/** Returns the bearer token, or empty when not signed in. */
using FArtifactTokenGetter = TFunction<FString()>;

/**
 * Client for the content service, signed in or anonymous for its whole life.
 * Game thread only, each callback fires once.
 * An error arrives with its outcome set.
 */
class FArtifactService
{
public:
	/**
	 * TokenGetter gives the bearer token, read fresh per request. Empty means not signed in.
	 * bAnonymous sends no token and never calls TokenGetter.
	 */
	explicit FArtifactService(const FString& BaseUrl, FArtifactTokenGetter TokenGetter, const bool bAnonymous = false);

	/** Cancels requests still in flight. Their callbacks do not fire. */
	~FArtifactService();

	FArtifactService(const FArtifactService&) = delete;
	FArtifactService& operator=(const FArtifactService&) = delete;

	/** GET items/{id}. */
	void FetchItemInfo(const FString& ItemId, FOnArtifactItemInfo OnDone);

	/**
	 * GET items/{id}/download-info, version or range sent as given. bPartOnDisk retries a 404 too.
	 * AcceptedAgreements, Id and Version, are sent only when anonymous.
	 */
	void GetDownloadInfo(
	    const FString& ItemId,
	    const FString& Version,
	    const FString& PluginName,
	    const bool bPartOnDisk,
	    FOnArtifactLink OnDone,
	    const TArray<FArtifactAgreement>& AcceptedAgreements = TArray<FArtifactAgreement>()
	);

	/** GET agreements/{id}. Current version and text. */
	void FetchAgreement(const FString& AgreementId, FOnArtifactAgreement OnDone);

	/** GET agreements/{id}/check. Not for anonymous use: the service needs a token. */
	void CheckAgreement(const FString& AgreementId, FOnArtifactAgreementCheck OnDone);

	/** POST agreements/{id}/accept with the version the user saw. Not for anonymous use: the service needs a token. */
	void AcceptAgreement(const FString& AgreementId, const int32 Version, FOnArtifactAgreementAccept OnDone);

	/** True when a token is at hand. Without one no signed-in call is sent. Always false when anonymous. */
	bool HasToken() const;

	/** True when calls carry no token. */
	bool IsAnonymous() const;

	/** Ends every call in flight as NotSignedIn. The subsystem calls it when the host signs out. No effect when anonymous. */
	void HandleSignOut();

private:
	struct FImpl;
	TSharedRef<FImpl, ESPMode::ThreadSafe> Impl;
};
