// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Containers/Array.h"
#include "Provenance/Interface/Write/IPendingRollForward.h"
#include "Templates/Function.h"
#include "Templates/SharedPointer.h"
#include "Templates/UnrealTemplate.h"

#include <atomic>

namespace UE::ProvenanceC2PA
{
/** Rolls the signing provenance forward, making InSuccessorParent its FAssetDataC2PA::ParentIngredientArchive. */
using FCommitRollForwardC2PA = TUniqueFunction<void(TArray<uint8>&& InSuccessorParent)>;

/** Rolls an FUnrealDataProvenanceC2PA forward to the version it signed, unless it changed since. */
class FPendingRollForwardC2PA : public AssetProvenance::IPendingRollForward, public FNoncopyable
{
public:

	/**
	 * @param InSuccessorParent @see SuccessorParent
	 * @param InOwnerFreshness @see OwnerFreshness
	 * @param InCommitRollForward Called at most once, only while InOwnerFreshness is still set.
	 */
	FPendingRollForwardC2PA(
		TArray<uint8> InSuccessorParent, TWeakPtr<std::atomic<bool>> InOwnerFreshness, FCommitRollForwardC2PA InCommitRollForward
		);

	virtual ~FPendingRollForwardC2PA() override;

	//~ Begin IPendingRollForward Interface
	virtual void Cancel() override;
	virtual AssetProvenance::ERollForwardResult Apply() override;
	//~ End IPendingRollForward Interface

private:

	/** Parent ingredient archive of the signed file. Handed to CommitRollForward, which stores it as FAssetDataC2PA::ParentIngredientArchive. */
	TArray<uint8> SuccessorParent;

	/** The owner's VersionFreshnessFlag. Null or false once the owner changed or was destroyed, which makes the roll forward stale. */
	const TWeakPtr<std::atomic<bool>> OwnerFreshness;

	/** Unset once the roll forward was applied or cancelled. */
	FCommitRollForwardC2PA CommitRollForward;
};
}
