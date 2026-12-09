// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Containers/Array.h"
#include "Containers/UnrealString.h"
#include "Delegates/Delegate.h"
#include "Internationalization/Text.h"
#include "Misc/Guid.h"
#include "Misc/Optional.h"

#include "ArtifactDownloaderTypes.generated.h"

struct FArtifactProgress;
struct FArtifactOutcome;
struct FArtifactQueryResult;

DECLARE_DELEGATE_OneParam(FOnArtifactProgress, const FArtifactProgress&);
DECLARE_DELEGATE_OneParam(FOnArtifactGetComplete, const FArtifactOutcome&);
DECLARE_DELEGATE_OneParam(FOnArtifactQueryComplete, const FArtifactQueryResult&);

/** Where a Get is. Add-ons append values, existing ones never change meaning. */
UENUM()
enum class EArtifactDownloaderState : uint8
{
	/** Behind other downloads in this editor. */
	Queued,
	/** Asking the service for item info or a signed URL. */
	FetchingLink,
	Downloading,
	/** Between download attempts, after a drop. */
	WaitingToRetry,
	/** Hashing the whole file. */
	Verifying,
	/** Rename and record, not cancellable. */
	Finishing,
	/** Ended, for any reason. The outcome says how. */
	Done
};

/** How a Query or Get ended. Add-ons append values, existing ones never change meaning. */
UENUM()
enum class EArtifactOutcome : uint8
{
	/** File at TargetPath. Hash-checked if downloaded now. */
	Ok,
	/** Token invalid, expired or missing. */
	NotSignedIn,
	/** 403 or 451, other than agreement_not_accepted or disabled. */
	Refused,
	/** An agreement is not accepted yet. */
	LicenseRequired,
	/** No such item or version, or none fits the range: 404, 410, disabled or withdrawn. */
	NotFound,
	/** Could not reach the service before any bytes moved. */
	Offline,
	/** Drops or stalls beyond the retry budget. Part kept. */
	NetworkFailed,
	/** Bad reply, 429 or 5xx beyond retries, another status, or storage refusing two links in a row. */
	ServiceError,
	/** Write failed for space. Part kept. */
	DiskFull,
	/** Folder cannot be created, or no permission. */
	TargetNotWritable,
	/** The old file is held open. Verified part kept. */
	TargetInUse,
	/** Hash wrong twice in a row, or storage sent more bytes than the file's size. */
	Corrupt,
	/** Our bug. The log says where. */
	InternalError
};

/** A license agreement, as the service names it. */
struct FArtifactAgreement
{
	FString Id;

	/** 1 or more. In a result: the current version on the service. */
	int32 Version = 0;

	/** The license text in a query result or a LicenseRequired outcome. Empty in a request. */
	FString Text;
};

/** Asks what is live for an item and what is on disk. */
struct FArtifactQueryRequest
{
	/** Stable slug from the service. */
	FString ItemId;

	/** Absolute. The record next to it gives the local version. */
	FString TargetPath;

	/** Fires on the game thread. */
	FOnArtifactQueryComplete OnComplete;
};

/** Asks for a version of an item on disk at TargetPath, verified. */
struct FArtifactGetRequest
{
	FString ItemId;

	/** Exact ("1.2.1") or a semver range ("^1.0.0"). */
	FString Version;

	/** Absolute, final location. */
	FString TargetPath;

	/** Sent to the service as the calling plugin. */
	FString PluginName;

	/** Agreements the user accepted. */
	TArray<FArtifactAgreement> AcceptedAgreements;

	/** Fires on the game thread, at most 4 times a second, and at each state change. */
	FOnArtifactProgress OnProgress;

	/** Fires on the game thread exactly once, never after Cancel. */
	FOnArtifactGetComplete OnComplete;
};

/** Where a Get is, for a progress bar. */
struct FArtifactProgress
{
	EArtifactDownloaderState State = EArtifactDownloaderState::Queued;
	int64 BytesDone = 0;

	/** 0 until the version is known. */
	int64 BytesTotal = 0;

	/** The exact version. Empty until the service picks one for a range. */
	FString Version;

	/** Grows on each resume. */
	int32 Attempt = 1;

	/** Only set in WaitingToRetry. */
	float RetryInSeconds = 0.f;
};

/** How a Get ended. */
struct FArtifactOutcome
{
	EArtifactOutcome Code = EArtifactOutcome::InternalError;

	/** One sentence a user can read. */
	FText Message;

	/** HTTP status, code and body detail, OS error. For logs and bug reports. */
	FString Detail;

	/** The exact version now on disk when Code is Ok. */
	FString Version;

	/** Matches the log. */
	FGuid RequestId;

	/** The missing agreements, when Code is LicenseRequired. */
	TArray<FArtifactAgreement> Agreements;
};

/** One version the service offers. */
struct FArtifactVersionInfo
{
	FString Version;
	int64 Size = 0;
};

/** What is live for an item, and what is on disk. */
struct FArtifactQueryResult
{
	/** Ok, Offline, NotFound, NotSignedIn, Refused, ServiceError or InternalError. */
	EArtifactOutcome Code = EArtifactOutcome::InternalError;

	/** Unset when the Query failed, or when nothing is labelled live. */
	TOptional<FString> LiveVersion;
	int64 LiveSize = 0;

	/** Every version the service offers, in the order the service lists them. Empty when the Query failed. */
	TArray<FArtifactVersionInfo> Versions;

	/** Set only if the file exists with the recorded size. */
	TOptional<FString> LocalVersion;

	/** Agreements the user still has to accept. */
	TArray<FArtifactAgreement> Agreements;

	FText Message;
};

/** What is on disk at a path, from the record. */
struct FArtifactLocalResult
{
	/** Set only if the file exists with the recorded size. */
	TOptional<FString> LocalVersion;
	int64 LocalSize = 0;
};
