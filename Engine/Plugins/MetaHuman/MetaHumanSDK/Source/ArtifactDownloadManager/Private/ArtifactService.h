// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Containers/Array.h"
#include "Containers/StringView.h"
#include "Containers/UnrealString.h"
#include "Delegates/Delegate.h"
#include "Interfaces/IHttpBase.h"
#include "Misc/Optional.h"
#include "Templates/Function.h"
#include "Templates/SharedPointer.h"
#include "Templates/ValueOrError.h"

#include "ArtifactDownloadManagerTypes.h"

namespace UE::ArtifactDownloadManager
{
/** Largest service reply read. A bigger one is cut off. */
inline constexpr int64 MaxServiceReplyBytes = 1024 * 1024;

/** Largest file size a reply may give. */
inline constexpr int64 MaxArtifactSizeBytes = 64ll * 1024 * 1024 * 1024;

/** Longest signed link accepted. */
inline constexpr int32 MaxLinkLength = 8192;

/** Longest service text kept for the log or Detail. */
inline constexpr int32 MaxServiceTextLength = 200;

/** One line, no control characters, MaxServiceTextLength at most. */
FString CleanServiceText(FStringView Text);

/** https, a host, no user info. Outside Shipping, http to 127.0.0.1 or localhost too. */
bool IsUsableLink(FStringView Url);
} // namespace UE::ArtifactDownloadManager

/** One file the service offers for an item. */
struct FArtifactFileInfo
{
	FString Version;
	int64 Size = 0;

	/** 64 lowercase hex characters. */
	FString Sha256;
};

/** GET items/{id}. */
struct FArtifactItemInfo
{
	FString Id;

	/** Unset when the service labels nothing as latest. */
	TOptional<FString> LatestVersion;

	/** Newest first, in semver order. */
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

	/** 64 lowercase hex characters. */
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

/** Why a service call failed. All text in it is cleaned. */
struct FArtifactServiceError
{
	/** 0 when no reply came back or nothing was sent. */
	int32 HttpStatus = 0;

	/** Why there is no reply. None when HttpStatus is set or the call was never sent. */
	EHttpFailureReason Reason = EHttpFailureReason::None;

	/** True when a reply came but could not be used, such as too large or a bad field. Always ServiceError. */
	bool bUnreadable = false;

	/** For logs and bug reports: the known code and the service's sentence, or the HTTP status. */
	FString Detail;

	/** The service's sentence, for the user. Empty when the body had none. */
	FString ServiceMessage;

	/** A known service error code, or empty. An unknown code is only logged. */
	FString Code;

	/** Only with agreement_required. Each one passed IsValidAgreement. */
	TArray<FArtifactAgreement> Agreements;

	/** The x-epic-correlation-id header. For the log. */
	FString ServiceRequestId;

	/** From the Retry-After header, whole seconds. 0 when absent. */
	int32 RetryAfterSeconds = 0;
};

using FArtifactItemInfoResult = TValueOrError<FArtifactItemInfo, FArtifactServiceError>;
using FArtifactLinkResult = TValueOrError<FArtifactLink, FArtifactServiceError>;
using FArtifactAgreementResult = TValueOrError<FArtifactAgreement, FArtifactServiceError>;
using FArtifactAgreementCheckResult = TValueOrError<FArtifactAgreementCheck, FArtifactServiceError>;
using FArtifactAgreementAcceptResult = TValueOrError<void, FArtifactServiceError>;

DECLARE_DELEGATE_OneParam(FOnArtifactItemInfo, const FArtifactItemInfoResult&);
DECLARE_DELEGATE_OneParam(FOnArtifactLink, const FArtifactLinkResult&);
DECLARE_DELEGATE_OneParam(FOnArtifactAgreement, const FArtifactAgreementResult&);
DECLARE_DELEGATE_OneParam(FOnArtifactAgreementCheck, const FArtifactAgreementCheckResult&);
DECLARE_DELEGATE_OneParam(FOnArtifactAgreementAccept, const FArtifactAgreementAcceptResult&);

/** Returns the bearer token, or empty when not signed in. */
using FArtifactTokenGetter = TFunction<FString()>;

/** Outcome for a service error: by code when known, else by HTTP status. No reply is Offline. */
EArtifactOutcome ArtifactOutcomeFromServiceError(const FArtifactServiceError& Error);

/** Client for the content service. Signed in only. Game thread only, each callback fires once. */
class FArtifactService
{
public:
	/** Without a getter the token comes from the online subsystem. Read fresh per request. */
	explicit FArtifactService(const FString& BaseUrl, FArtifactTokenGetter TokenGetter = nullptr);

	/** Cancels requests still in flight. Their callbacks do not fire. */
	~FArtifactService();

	FArtifactService(const FArtifactService&) = delete;
	FArtifactService& operator=(const FArtifactService&) = delete;

	/** GET items/{id}. */
	void FetchItemInfo(const FString& ItemId, FOnArtifactItemInfo OnDone);

	/** GET items/{id}/download-info for a version or range. With bPartOnDisk a 404 is retried too. */
	void GetDownloadInfo(
	    const FString& ItemId,
	    const FString& Version,
	    const FString& PluginName,
	    const TArray<FArtifactAgreement>& AcceptedAgreements,
	    const bool bPartOnDisk,
	    FOnArtifactLink OnDone
	);

	/** GET agreements/{id}. Current version and text. */
	void FetchAgreement(const FString& AgreementId, FOnArtifactAgreement OnDone);

	/** GET agreements/{id}/check. */
	void CheckAgreement(const FString& AgreementId, FOnArtifactAgreementCheck OnDone);

	/** POST agreements/{id}/accept with the version the user saw. */
	void AcceptAgreement(const FString& AgreementId, const int32 Version, FOnArtifactAgreementAccept OnDone);

	/** True when a token is at hand. Without one no call is sent. */
	bool HasToken() const;

	/** Ends every call in flight as NotSignedIn. Runs on the online subsystem's sign-out. */
	void HandleSignOut();

private:
	struct FImpl;
	TSharedRef<FImpl, ESPMode::ThreadSafe> Impl;
};
