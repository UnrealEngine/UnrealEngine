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

// The handle at the end of the forwarding chain, which is the one that gets the value.
static TCompileHandleUntyped FollowForwards(const TCompileHandleUntyped& Handle)
{
	TCompileHandleUntyped End = Handle;
	for (FIoHash Next = GCurrentCompileSession->GetDataItemForward(End.Identity); !Next.IsZero(); Next = GCurrentCompileSession->GetDataItemForward(End.Identity))
	{
		End.Identity = Next;
	}
	return End;
}

// Suspends the calling query until the handle is finalized, through any forwards.
static void WaitUntilFinalized(const TCompileHandleUntyped& Handle, const FDataItemType* ReaderType = nullptr)
{
	check(!Handle.Identity.IsZero());
	check(GCurrentCompileSession != nullptr);

	// The chain can grow while the query is suspended, so it is followed again each time.
	while (GCurrentCompileSession->GetDataItemState(Handle.Identity) != EDataItemState::Finalized)
	{
		// The context is only null for the host, which cannot suspend.
		checkf(GCurrentCompileContext != nullptr, TEXT("Handle %ls was read by the host before it was finalized."), *LexToString(Handle.Identity));
		GCurrentCompileContext->Suspend(FollowForwards(Handle));
	}

	if (GCurrentCompileContext != nullptr)
	{
		// Every handle in the chain is a dependency: a change to any of them changes what was read.
		for (FIoHash Link = Handle.Identity; !Link.IsZero(); Link = GCurrentCompileSession->GetDataItemForward(Link))
		{
			GCurrentCompileContext->NotifyHandleOpened(Link, ReaderType);
		}
	}
}

const void* TCompileHandleUntyped::GetUntyped(const FDataItemType* ReaderType) const
{
	if (Identity.IsZero())
	{
		return nullptr;
	}

	WaitUntilFinalized(*this, ReaderType);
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
	GCurrentCompileContext->FinalizeHandleEmpty(Identity);
}

void FOutputHandleUntyped::FinalizeForward(const TCompileHandleUntyped& Target) const
{
	check(!Identity.IsZero() && !Target.Identity.IsZero());
	check(GCurrentCompileContext != nullptr);
	GCurrentCompileContext->FinalizeHandleForward(Identity, Target.Identity);
}

void FOutputHandleUntyped::FinalizeUntyped(void* Object, const FDataItemType* Type) const
{
	check(!Identity.IsZero());
	check(GCurrentCompileContext != nullptr);
	GCurrentCompileContext->FinalizeHandle(Identity, Object, Type);
}
