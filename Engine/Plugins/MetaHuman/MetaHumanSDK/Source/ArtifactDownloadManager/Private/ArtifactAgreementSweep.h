// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Containers/Array.h"
#include "Containers/UnrealString.h"
#include "Misc/Guid.h"
#include "Templates/Function.h"
#include "Templates/SharedPointer.h"
#include "Templates/ValueOrError.h"

#include "ArtifactDownloadManagerCommon.h"
#include "ArtifactDownloadManagerTypes.h"
#include "ArtifactService.h"

/** The agreements still missing, each with Id, current Version and Text. Or the first service error. */
using FArtifactAgreementSweepResult = TValueOrError<TArray<FArtifactAgreement>, FArtifactError>;

/**
 * Finds the agreements not accepted yet, accepting those in CallerAccepted at the current version.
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

	TArray<FArtifactAgreement> Missing;

	/** One entry per id checked so far, for the log line. */
	FString Notes;

	/** Set by Cancel and by the end. */
	bool bOver = false;
};
