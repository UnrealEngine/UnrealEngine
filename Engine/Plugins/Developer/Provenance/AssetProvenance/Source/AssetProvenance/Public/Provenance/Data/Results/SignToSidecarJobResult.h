// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Provenance/Data/Jobs/SignToSidecarJob.h"
#include "Provenance/Data/Results/SignToSidecarWithSettingsResult.h"
#include "Provenance/Errors/SignToSidecarWithSettingsError.h"
#include "Templates/UniquePtr.h"
#include "Templates/UnrealTemplate.h"
#include "Templates/ValueOrError.h"

namespace UE::AssetProvenance
{
/**
 * What the task from DataProvenanceSigningUtils::LaunchSignToSidecar returns.
 * Destroy it on the thread that owns the data, because its pending roll forward applies then.
 */
class ASSETPROVENANCE_API FSignToSidecarJobResult : public FNoncopyable
{
public:

	FSignToSidecarJobResult(FSignToSidecarJob InJob, TValueOrError<FSignToSidecarWithSettingsResult, FSignToSidecarWithSettingsError> InSigned);
	FSignToSidecarJobResult(FSignToSidecarJobResult&& InOther);
	FSignToSidecarJobResult& operator=(FSignToSidecarJobResult&& InOther);
	~FSignToSidecarJobResult();

	/** @return What signing produced. Its pending roll forward applies on ReleaseProvenance, or when this result is destroyed. */
	TValueOrError<FSignToSidecarWithSettingsResult, FSignToSidecarWithSettingsError>& GetSigned() { return Signed; }

	/**
	 * Applies the pending roll forward unless it was cancelled, then gives up the data. Call it once.
	 * @return The data that was signed.
	 */
	TUniquePtr<IDataProvenance> ReleaseProvenance();

private:

	/** The job, with its data until ReleaseProvenance and its files until this result is destroyed. */
	FSignToSidecarJob Job;

	/** Declared after Job, so its pending roll forward is applied before Job is destroyed. */
	TValueOrError<FSignToSidecarWithSettingsResult, FSignToSidecarWithSettingsError> Signed;
};
}
