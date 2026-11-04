// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"

#include "MetaHumanAnimatorIdentityTypes.h"

class UMetaHumanIdentity;

/**
 * Helpers shared by the identity verbs and by the identity async results.
 *
 * These cross a translation unit boundary because UMetaHumanIdentityRigAsyncResult settles from the AutoRig service
 * reply and has to report that outcome exactly as the verbs do. Every other helper in this namespace stays file-local
 * to whichever translation unit uses it.
 */
namespace MetaHumanAnimatorToolsetPrivate
{

/**
 * Compose the single classified error string returned to the model.
 * The framework suppresses a result's value once an error is set, so the error string has to carry the whole failure
 * story: the stable bracketed label, the condition that failed, and the action that recovers from it.
 */
FString MakeIdentityError(const TCHAR* InLabel, const FString& InCondition, const FString& InRecovery);

/**
 * Recompute the whole gate ledger from the asset.
 * Nothing here is read from stored workflow state, so an identity partially built by the editor UI or by an earlier
 * session produces the same ledger as one built entirely through these verbs.
 */
TArray<FIdentityGate> BuildGateLedger(UMetaHumanIdentity* InIdentity);

/** Populate the shared mutation payload for a successful operation. */
FIdentityMutationResult MakeMutationResult(UMetaHumanIdentity* InIdentity, const FString& InAssetPath);

}
