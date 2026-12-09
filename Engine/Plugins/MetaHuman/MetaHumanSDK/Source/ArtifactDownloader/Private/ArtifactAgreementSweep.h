// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Containers/Array.h"
#include "Containers/UnrealString.h"
#include "Misc/Guid.h"
#include "Templates/Function.h"
#include "Templates/SharedPointer.h"
#include "Templates/ValueOrError.h"

#include "ArtifactDownloaderCommon.h"
#include "ArtifactDownloaderTypes.h"
#include "ArtifactService.h"

/** What a sweep found. */
struct FArtifactAgreementState
{
	/** The agreements still missing, each with Id, current Version and Text. */
	TArray<FArtifactAgreement> Missing;

	/** Anonymous only: the agreements in CallerAccepted at the current version, Id and Version. For download-info. */
	TArray<FArtifactAgreement> AcceptedByCaller;
};

/** What the sweep found, or the first service error. */
using FArtifactAgreementSweepResult = TValueOrError<FArtifactAgreementState, FArtifactError>;

/**
 * Finds the agreements not accepted yet. Signed in: accepts those in CallerAccepted at the current version.
 * Anonymous: the service keeps no accept, so those are only reported back.
 * Game thread. OnDone fires once, never after Cancel or destruction.
 */
class FArtifactAgreementSweep : public TSharedFromThis<FArtifactAgreementSweep>
{
public:
	/** Service must outlive the sweep. AgreementIds must not be empty. */
	static TSharedRef<FArtifactAgreementSweep> Start(
	    FArtifactService& Service,
	    const FGuid& RequestId,
	    const TArray<FString>& AgreementIds,
	    const TArray<FArtifactAgreement>& CallerAccepted,
	    TFunction<void(FArtifactAgreementSweepResult&&)> OnDone
	);

	/** Same as Cancel. */
	~FArtifactAgreementSweep();

	/** OnDone does not fire after this returns. */
	void Cancel();

private:
	FArtifactAgreementSweep(
	    FArtifactService& InService,
	    const FGuid& InRequestId,
	    const TArray<FString>& InAgreementIds,
	    const TArray<FArtifactAgreement>& InCallerAccepted,
	    TFunction<void(FArtifactAgreementSweepResult&&)> InOnDone
	);

	/** Checks the next id, or ends when none is left. */
	void CheckNext();

	void HandleCheck(const FArtifactAgreementCheckResult& Result);
	void HandleAccept(const FArtifactAgreementAcceptResult& Result);
	void HandleText(const FArtifactAgreementResult& Result);

	/** True when CallerAccepted has the id at this version. */
	bool IsAcceptedByCaller(const FString& Id, const int32 Version) const;

	/** Notes how the current id went, for the log line. */
	void Note(const int32 Version, const TCHAR* How);

	/** Logs the line and fires OnDone. */
	void End(FArtifactAgreementSweepResult&& Result);

	FArtifactService& Service;
	FGuid RequestId;
	TArray<FString> AgreementIds;
	TArray<FArtifactAgreement> CallerAccepted;
	TFunction<void(FArtifactAgreementSweepResult&&)> OnDone;

	/** The id being checked. */
	int32 Index = 0;

	/** Current version of the id being checked. */
	int32 CurrentVersion = 0;

	FArtifactAgreementState State;

	/** One entry per id checked so far, for the log line. */
	FString Notes;

	/** Set by Cancel and by the end. */
	bool bOver = false;
};
