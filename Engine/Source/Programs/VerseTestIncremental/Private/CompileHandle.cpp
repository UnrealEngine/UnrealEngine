// Copyright Epic Games, Inc. All Rights Reserved.

#include "CompileHandle.h"

#include "CompileContext.h"
#include "CompileSession.h"

#include "Misc/AssertionMacros.h"
#include "Templates/UnrealTemplate.h"

ICompileSession* GCurrentCompileSession = nullptr;

FIoHash MakeHandleIdentity(const FIoHash& QueryIdentity, uint32 Index)
{
	FIoHashBuilder Builder;
	Builder.Update(QueryIdentity.GetBytes(), sizeof(FIoHash::ByteArray));
	Builder.Update(&Index, sizeof(Index));
	return Builder.Finalize();
}

// Suspends the calling query until the handle is finalized.
static void WaitUntilFinalized(const TCompileHandleUntyped& Handle)
{
	check(!Handle.Identity.IsZero());
	check(GCurrentCompileSession != nullptr);

	if (GCurrentCompileSession->GetDataItemState(Handle.Identity) != EDataItemState::Finalized)
	{
		// The context is only null for the host, which cannot suspend.
		checkf(GCurrentCompileContext != nullptr, TEXT("Handle %ls was read by the host before it was finalized."), *LexToString(Handle.Identity));
		GCurrentCompileContext->Suspend(Handle);
	}

	if (GCurrentCompileContext != nullptr)
	{
		GCurrentCompileContext->NotifyHandleOpened(Handle.Identity);
	}
}

const void* TCompileHandleUntyped::GetUntyped() const
{
	if (Identity.IsZero())
	{
		return nullptr;
	}

	WaitUntilFinalized(*this);
	return GCurrentCompileSession->GetDataItem(Identity);
}

bool TCompileHandleUntyped::IsEmpty() const
{
	WaitUntilFinalized(*this);
	return GCurrentCompileSession->IsDataItemEmpty(Identity);
}

FMemoryView TCompileHandleUntyped::GetBytes() const
{
	WaitUntilFinalized(*this);
	return GCurrentCompileSession->GetDataItemBytes(Identity);
}

FIoHash TCompileHandleUntyped::GetContentHash() const
{
	WaitUntilFinalized(*this);
	return GCurrentCompileSession->GetDataItemContentHash(Identity);
}

void FOutputHandleUntyped::FinalizeBytes(TArray64<uint8>&& Bytes) const
{
	check(!Identity.IsZero());
	check(GCurrentCompileContext != nullptr);
	GCurrentCompileContext->FinalizeHandleBytes(Identity, MoveTemp(Bytes));
}

void FOutputHandleUntyped::FinalizeEmpty() const
{
	check(!Identity.IsZero());
	check(GCurrentCompileContext != nullptr);
	GCurrentCompileContext->FinalizeEmptyHandle(Identity);
}

void FOutputHandleUntyped::FinalizeUntyped(void* Object, const FDataItemType* Type) const
{
	check(!Identity.IsZero());
	check(GCurrentCompileContext != nullptr);
	GCurrentCompileContext->FinalizeHandle(Identity, Object, Type);
}
