// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Provenance/Data/Results/SignAndEmbedToJobResult.h"

#include "Misc/AssertionMacros.h"

namespace UE::AssetProvenance
{
FSignAndEmbedToJobResult::FSignAndEmbedToJobResult(
	FSignAndEmbedToJob InJob, TValueOrError<FSignAndEmbedToWithSettingsResult, FSignAndEmbedToWithSettingsError> InSigned
	)
	: Job(MoveTemp(InJob))
	, Signed(MoveTemp(InSigned))
{
}

FSignAndEmbedToJobResult::FSignAndEmbedToJobResult(FSignAndEmbedToJobResult&& InOther)
	: Job(MoveTemp(InOther.Job))
	, Signed(MoveTemp(InOther.Signed))
{
}

FSignAndEmbedToJobResult& FSignAndEmbedToJobResult::operator=(FSignAndEmbedToJobResult&& InOther)
{
	// Signed first, so the replaced roll forward applies while the replaced data still exists.
	Signed = MoveTemp(InOther.Signed);
	Job = MoveTemp(InOther.Job);
	return *this;
}

FSignAndEmbedToJobResult::~FSignAndEmbedToJobResult() = default;

TUniquePtr<IDataProvenance> FSignAndEmbedToJobResult::ReleaseProvenance()
{
	checkf(Job.Provenance, TEXT("ReleaseProvenance was already called."));

	// Before the data leaves: the caller can hand it to another thread, where the roll forward would race with that thread.
	if (Signed.HasValue())
	{
		Signed.GetValue().Signed.PendingRollForward.Reset();
	}
	return MoveTemp(Job.Provenance);
}
}
