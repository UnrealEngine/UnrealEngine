// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Provenance/Signing/PendingRollForwardC2PA.h"

#include "Misc/AssertionMacros.h"

namespace UE::ProvenanceC2PA::PendingRollForwardDetail
{
static AssetProvenance::ERollForwardResult ApplyOnce(
	FCommitRollForwardC2PA& InOutCommitRollForward, TArray<uint8>& InOutSuccessorParent, const TWeakPtr<std::atomic<bool>>& InOwnerFreshness
	)
{
	using AssetProvenance::ERollForwardResult;

	if (!InOutCommitRollForward)
	{
		return ERollForwardResult::Success;
	}

	FCommitRollForwardC2PA CommitRollForward = MoveTemp(InOutCommitRollForward);
	InOutCommitRollForward = nullptr;

	// Rolling forward replaces the history with what was signed, so anything recorded since would be lost.
	const TSharedPtr<std::atomic<bool>> Freshness = InOwnerFreshness.Pin();
	if (!Freshness || !*Freshness)
	{
		return ERollForwardResult::Stale;
	}

	CommitRollForward(MoveTemp(InOutSuccessorParent));
	return ERollForwardResult::Success;
}
}

namespace UE::ProvenanceC2PA
{
FPendingRollForwardC2PA::FPendingRollForwardC2PA(
	TArray<uint8> InSuccessorParent, TWeakPtr<std::atomic<bool>> InOwnerFreshness, FCommitRollForwardC2PA InCommitRollForward
	)
	: SuccessorParent(MoveTemp(InSuccessorParent))
	, OwnerFreshness(MoveTemp(InOwnerFreshness))
	, CommitRollForward(MoveTemp(InCommitRollForward))
{
}

FPendingRollForwardC2PA::~FPendingRollForwardC2PA()
{
	const AssetProvenance::ERollForwardResult Result = PendingRollForwardDetail::ApplyOnce(CommitRollForward, SuccessorParent, OwnerFreshness);
	ensureMsgf(Result != AssetProvenance::ERollForwardResult::Stale,
		TEXT("The provenance changed or was destroyed before its pending roll forward was applied, so it was not rolled forward.")
		);
}

void FPendingRollForwardC2PA::Cancel()
{
	CommitRollForward = nullptr;
}

AssetProvenance::ERollForwardResult FPendingRollForwardC2PA::Apply()
{
	return PendingRollForwardDetail::ApplyOnce(CommitRollForward, SuccessorParent, OwnerFreshness);
}
}
