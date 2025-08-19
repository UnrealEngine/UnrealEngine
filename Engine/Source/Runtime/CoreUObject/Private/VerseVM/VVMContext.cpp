// Copyright Epic Games, Inc. All Rights Reserved.

#if WITH_VERSE_VM || defined(__INTELLISENSE__)
#include "VerseVM/VVMContext.h"
#include "AutoRTFM.h"
#include "VerseVM/VVMFailureContext.h"
#include "VerseVM/VVMLog.h"
#include "VerseVM/VVMStoppedWorld.h"
#include "VerseVM/VVMVerseException.h"

namespace Verse
{

void FIOContext::DieIfInvariantsBroken() const
{
	V_DIE_UNLESS(GetImpl()->IsLive());
	V_DIE_IF(GetImpl()->HasAccess());
}

void FIOContext::PairHandshake(FContext Context, TFunctionRef<void(FHandshakeContext)> HandshakeAction) const
{
	DieIfInvariantsBroken();
	GetImpl()->PairHandshake(Context.GetImpl(), HandshakeAction);
	DieIfInvariantsBroken();
}

void FIOContext::SoftHandshake(TFunctionRef<void(FHandshakeContext)> HandshakeAction) const
{
	DieIfInvariantsBroken();
	GetImpl()->SoftHandshake(HandshakeAction);
	DieIfInvariantsBroken();
}

// This is the unstructured STW API. It lets you control how you resume threads.
FStoppedWorld FIOContext::StopTheWorld() const
{
	DieIfInvariantsBroken();
	return GetImpl()->StopTheWorld();
}

// This is the structured STW API.
void FIOContext::HardHandshake(TFunctionRef<void(FHardHandshakeContext)> HandshakeAction) const
{
	DieIfInvariantsBroken();
	GetImpl()->HardHandshake(HandshakeAction);
	DieIfInvariantsBroken();
}

FStopRequest FHandshakeContext::RequestStop() const
{
	GetImpl()->RequestStop();
	return FStopRequest(*this);
}

void FContext::RaiseVerseRuntimeError(const Verse::ERuntimeDiagnostic Diagnostic, const FText& ErrorMsg)
{
	AutoRTFM::UnreachableIfClosed("#jira SOL-8415");

	FVerseExceptionReporter::OnVerseRuntimeError.Broadcast(Diagnostic, ErrorMsg);

	FRunningContext RunningContext(FRunningContextPromise{});
	if (Verse::FNativeFrame* NativeFrame = RunningContext.NativeFrame())
	{
		VFailureContext* Failure = NativeFrame->RootFailureContext();

		// Abort all the transactions owned by the VVM.
		Failure->Fail(RunningContext);

		// Cascade-abort the outer transaction. This immediately rolls back
		// the transaction, but does not immediately pop it from the AutoRTFM
		// transaction stack. Once execution reaches the open -> closed
		// boundary, this transaction is popped and all outer transactions will
		// be aborted.
		AutoRTFM::ForTheRuntime::CascadingAbortRollbackTransaction();
	}
}

} // namespace Verse
#endif // WITH_VERSE_VM || defined(__INTELLISENSE__)
