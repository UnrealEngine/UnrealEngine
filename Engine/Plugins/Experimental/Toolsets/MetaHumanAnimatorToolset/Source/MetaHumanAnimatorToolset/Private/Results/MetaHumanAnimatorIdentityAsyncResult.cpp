// Copyright Epic Games, Inc. All Rights Reserved.

#include "MetaHumanAnimatorIdentityAsyncResult.h"

#include "MetaHumanAnimatorIdentityInternal.h"
#include "MetaHumanIdentity.h"
#include "MetaHumanIdentityParts.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(MetaHumanAnimatorIdentityAsyncResult)

void UMetaHumanIdentityAsyncResultBase::AttachIdentity(UMetaHumanIdentity* InIdentity)
{
	// This result roots itself for the operation's lifetime. Nothing upstream keeps it alive: the tool call machinery
	// hands it to a UAsyncFunctionResultFutureHandler that stores it in a plain TObjectPtr with no UPROPERTY, which is
	// not a GC reference. A verb that resolves inside its own call would survive regardless, but one that waits on an
	// external service can otherwise be collected before its completion callback runs. ReleaseRetainedObjects undoes this.
	AddToRoot();

	Identity = InIdentity;
	if (IsValid(InIdentity))
	{
		InIdentity->AddToRoot();
	}
}

void UMetaHumanIdentityAsyncResultBase::ReleaseRetainedObjects()
{
	if (IsValid(Identity))
	{
		Identity->RemoveFromRoot();
	}

	RemoveFromRoot();
}

void UMetaHumanIdentityMutationAsyncResult::Complete(FIdentityMutationResult InValue)
{
	if (bFinished)
	{
		return;
	}
	bFinished = true;

	MaybeBroadcastSuccessfulCompletion(MoveTemp(InValue), Value);
	ReleaseRetainedObjects();
}

void UMetaHumanIdentityAsyncResultBase::Fail(const FString& InError)
{
	if (bFinished)
	{
		return;
	}
	bFinished = true;

	SetError(InError);
	ReleaseRetainedObjects();
}

void UMetaHumanIdentityFrameAsyncResult::CompleteFrame(FIdentityFrameResult InValue)
{
	if (bFinished)
	{
		return;
	}
	bFinished = true;

	MaybeBroadcastSuccessfulCompletion(MoveTemp(InValue), Value);
	ReleaseRetainedObjects();
}

void UMetaHumanIdentityRigAsyncResult::BeginWaitForAutoRig()
{
	AutoRigFinishedHandle = Identity->OnAutoRigServiceFinishedDelegate.AddUObject(this, &UMetaHumanIdentityRigAsyncResult::HandleAutoRigServiceFinished);
}

void UMetaHumanIdentityRigAsyncResult::ReleaseRetainedObjects()
{
	// Unbound first, so no callback can observe a result that has already settled.
	if (AutoRigFinishedHandle.IsValid() && IsValid(Identity))
	{
		Identity->OnAutoRigServiceFinishedDelegate.Remove(AutoRigFinishedHandle);
	}
	AutoRigFinishedHandle.Reset();

	UMetaHumanIdentityAsyncResultBase::ReleaseRetainedObjects();
}

void UMetaHumanIdentityRigAsyncResult::HandleAutoRigServiceFinished(bool bInSuccess)
{
	if (bFinished)
	{
		return;
	}

	if (!IsValid(Identity))
	{
		Fail(MetaHumanAnimatorToolsetPrivate::MakeIdentityError(TEXT("InvalidState:IdentityDiscarded"),
			TEXT("The identity was destroyed while the AutoRig request was in flight."),
			TEXT("Reload the identity asset and retry. Do not delete the asset while a tool call is in flight.")));
		return;
	}

	if (!bInSuccess)
	{
		Fail(MetaHumanAnimatorToolsetPrivate::MakeIdentityError(TEXT("ServiceError:AutoRigFailed"),
			TEXT("The AutoRig service did not return a rig for this identity."),
			TEXT("Check the editor log for the service response. Confirm the user's MetaHuman session is still valid and that the conformed face is well formed, then retry.")));
		return;
	}

	UMetaHumanIdentityFace* Face = Identity->FindPartOfClass<UMetaHumanIdentityFace>();
	if (Face == nullptr)
	{
		Fail(MetaHumanAnimatorToolsetPrivate::MakeIdentityError(TEXT("InvalidState:NoFacePart"),
			TEXT("The identity's Face component was removed while the AutoRig request was in flight."),
			TEXT("Reload the identity asset and retry.")));
		return;
	}

	Identity->MarkPackageDirty();

	Complete(MetaHumanAnimatorToolsetPrivate::MakeMutationResult(Identity, Identity->GetPathName()));
}
