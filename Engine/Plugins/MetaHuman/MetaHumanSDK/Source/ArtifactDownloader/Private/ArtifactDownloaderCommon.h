// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Containers/Array.h"
#include "Containers/UnrealString.h"
#include "HAL/Platform.h"
#include "Templates/SharedPointer.h"
#include "Templates/ValueOrError.h"

#include "ArtifactDownloaderTypes.h"

class FJsonObject;

/** Why a step failed: the outcome a Get ends with if nothing retries it. */
struct FArtifactError
{
	EArtifactOutcome Code = EArtifactOutcome::InternalError;

	/** HTTP status, service code and sentence, or OS error. For the log and FArtifactOutcome::Detail. */
	FString Detail;

	/** The service's sentence, for Message on Refused. Often empty. */
	FString ServiceMessage;

	/** 0 when no reply came back. */
	int32 HttpStatus = 0;

	/** With LicenseRequired only. */
	TArray<FArtifactAgreement> Agreements;
};

/** A step that has no value to give back. */
using FArtifactResult = TValueOrError<void, FArtifactError>;

namespace UE::ArtifactDownloader
{
/** An error with only a code, a detail and a status. */
[[nodiscard]] FArtifactError MakeArtifactError(const EArtifactOutcome Code, const FString& Detail, const int32 HttpStatus = 0);

/** The text as a JSON object, or null. */
TSharedPtr<FJsonObject> ParseJsonObject(const FString& Text);

/**
 * Detail is What and the OS error. No space: DiskFull.
 * Held open: TargetInUse, if bHeldOpenMeansInUse. Else TargetNotWritable.
 */
[[nodiscard]] FArtifactError MakeOsError(const FString& What, const uint32 OsError, const bool bHeldOpenMeansInUse);

/** True for an https URL. The one https rule. */
bool IsHttpsUrl(const FString& Url);

/** Scheme, host and port, for the log. Never the user info, path or query. */
FString GetUrlOriginForLog(const FString& Url);
} // namespace UE::ArtifactDownloader
