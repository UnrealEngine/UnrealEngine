// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"
#include "AsyncFunctionResult/AsyncFunctionResult.h"
#include "UObject/StrongObjectPtr.h"

#include "MetaHumanAnimatorIdentityTypes.h"

#include "MetaHumanAnimatorIdentityAsyncResult.generated.h"

class UMetaHumanIdentity;
class UMetaHumanIdentityFace;
struct FPredictiveSolversResult;

/**
 * Shared lifetime and failure handling for the MetaHuman Identity async results.
 *
 * This carries no result payload of its own, so each concrete result reflects exactly one payload property and the
 * model is never shown a second, empty payload alongside the real one.
 */
UCLASS(BlueprintType)
class UMetaHumanIdentityAsyncResultBase : public UAsyncFunctionResult
{
	GENERATED_BODY()

public:
	/** Internal retained identity for the operation lifetime. */
	UPROPERTY()
	TObjectPtr<UMetaHumanIdentity> Identity;

	/** Retain the identity so it survives until this result completes. */
	void AttachIdentity(UMetaHumanIdentity* InIdentity);

	/** Complete with a classified error string. Safe to call once; later calls are ignored. */
	void Fail(const FString& InError);

protected:
	/** Release the retained identity and this result. */
	virtual void ReleaseRetainedObjects();

	/** Guards against double completion, whether from this tool or from a framework-initiated terminal path. */
	bool bFinished = false;
};

/**
 * Async result envelope for the MetaHuman Identity creation verbs. The framework resolves the complete Value or a
 * terminal classified error within the same model call.
 */
UCLASS(BlueprintType)
class UMetaHumanIdentityMutationAsyncResult : public UMetaHumanIdentityAsyncResultBase
{
	GENERATED_BODY()

public:
	/** Complete mutation result. It is only meaningful on success; terminal failures use the inherited error channel. */
	UPROPERTY(BlueprintReadOnly, Category = "MetaHuman Identity Result")
	FIdentityMutationResult Value;

	/** Complete successfully with the supplied payload. Safe to call once; later calls are ignored. */
	void Complete(FIdentityMutationResult InValue);
};

/**
 * Async result envelope for GenerateIdentityRig.
 *
 * CreateDNAForIdentity dispatches a request to the AutoRig cloud service and returns void. The outcome arrives later
 * on the identity's OnAutoRigServiceFinishedDelegate. This result binds that delegate and settles when it fires.
 */
UCLASS(BlueprintType)
class UMetaHumanIdentityRigAsyncResult : public UMetaHumanIdentityMutationAsyncResult
{
	GENERATED_BODY()

public:
	/**
	 * Bind the identity's AutoRig completion delegate so this result settles when the service replies.
	 *
	 * Call this before dispatching the request. CreateDNAForIdentity can fail its own validation and broadcast the
	 * delegate before it returns, so binding afterwards would miss an immediate failure and leave the result unresolved.
	 */
	void BeginWaitForAutoRig();

protected:
	/** Also unbinds the AutoRig delegate, so no callback runs after this result has settled. */
	virtual void ReleaseRetainedObjects() override;

private:
	/** Settle this result from the AutoRig service reply. */
	void HandleAutoRigServiceFinished(bool bInSuccess);

	/** Handle of the bound completion delegate, if any. */
	FDelegateHandle AutoRigFinishedHandle;
};

/**
 * Async result envelope for PrepareIdentityForPerformance.
 *
 * Predictive solver training runs in the background. This result settles after the trained solvers are applied on the
 * game thread, or with a classified error when training fails or is cancelled. Edits to the identity's rig during
 * training are not detected; the solvers trained from the starting rig are applied.
 */
UCLASS(BlueprintType)
class UMetaHumanIdentityPreparationResult : public UMetaHumanIdentityMutationAsyncResult
{
	GENERATED_BODY()

public:
	/** Start background solver training for the attached identity's face. Call once, after AttachIdentity. */
	void Start(UMetaHumanIdentityFace* InFace);

protected:
	/** Also cancels the background training if this result is settled before training reports back. */
	virtual void ReleaseRetainedObjects() override;

private:
	//~ Operation state for the training run. It lives no longer than this result; if the result is collected first, its
	//~ callbacks become no-ops. The completion delegate separately keeps the face alive until the engine removes its task.
	struct FPreparationState;
	TSharedPtr<FPreparationState> State;

	void UpdateTrainingProgress(float InProgress);
	void RequestCancel();
	//~ InTrainedFace is the completion delegate's payload; it only keeps the face alive until the engine removes its task.
	void ReceiveTrainingResult(const FPredictiveSolversResult& InResult, TStrongObjectPtr<UMetaHumanIdentityFace> InTrainedFace);
	void FailPreparation(FPreparationState& InState, const TCHAR* InCode, const TCHAR* InMessage, const TCHAR* InRecovery);
};

/**
 * Async result envelope for PromoteAndTrackFrame. The framework resolves the complete FrameValue or a terminal
 * classified error within the same model call.
 */
UCLASS(BlueprintType)
class UMetaHumanIdentityFrameAsyncResult : public UMetaHumanIdentityAsyncResultBase
{
	GENERATED_BODY()

public:
	/** Complete frame promotion and tracking result. It is only meaningful on success. */
	UPROPERTY(BlueprintReadOnly, Category = "MetaHuman Identity Result")
	FIdentityFrameResult Value;

	/** Complete successfully with the supplied frame payload. Safe to call once; later calls are ignored. */
	void CompleteFrame(FIdentityFrameResult InValue);
};
