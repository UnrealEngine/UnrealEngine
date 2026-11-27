// Copyright Epic Games, Inc. All Rights Reserved.

#include "CompileHandle.h"

#include "CompileContext.h"
#include "CompileSession.h"

#include "HAL/UnrealMemory.h"
#include "Misc/AssertionMacros.h"

ICompileSession* GCurrentCompileSession = nullptr;

// Suspends the calling query until the handle is finalized.
static void WaitUntilFinalized(const TCompileHandleUntyped& Handle)
{
	check(Handle.HandleId != 0);
	check(GCurrentCompileSession != nullptr);

	if (GCurrentCompileSession->GetDataItemState(Handle.HandleId) != EDataItemState::Finalized)
	{
		// The context is only null for the host, which cannot suspend.
		checkf(GCurrentCompileContext != nullptr, TEXT("Handle %llu was read by the host before it was finalized."), Handle.HandleId);
		GCurrentCompileContext->Suspend(Handle);
	}
}

const void* TCompileHandleUntyped::GetUntyped() const
{
	if (HandleId == 0)
	{
		return nullptr;
	}

	WaitUntilFinalized(*this);
	return GCurrentCompileSession->GetDataItem(HandleId);
}

bool TCompileHandleUntyped::IsEmpty() const
{
	WaitUntilFinalized(*this);
	return GCurrentCompileSession->IsDataItemEmpty(HandleId);
}

FMemoryView TCompileHandleUntyped::GetBytes() const
{
	WaitUntilFinalized(*this);
	return GCurrentCompileSession->GetDataItemBytes(HandleId);
}

FIoHash TCompileHandleUntyped::GetContentHash() const
{
	WaitUntilFinalized(*this);
	return GCurrentCompileSession->GetDataItemContentHash(HandleId);
}

void FOutputHandleUntyped::Finalize() const
{
	check(HandleId != 0);
	check(GCurrentCompileContext != nullptr);
	GCurrentCompileContext->FinalizeHandle(HandleId);
}

void FOutputHandleUntyped::FinalizeEmpty() const
{
	check(HandleId != 0);
	check(GCurrentCompileContext != nullptr);
	GCurrentCompileContext->FinalizeEmptyHandle(HandleId);
}

FMutableMemoryView FOutputHandleUntyped::AllocateBytes(uint64 Size) const
{
	return FMutableMemoryView(AllocateUntyped(Size, DEFAULT_ALIGNMENT, nullptr), Size);
}

void* FOutputHandleUntyped::AllocateUntyped(uint64 Size, uint64 Alignment, const FDataItemType* Type) const
{
	check(HandleId != 0);
	check(GCurrentCompileSession != nullptr);
	check(GCurrentCompileContext != nullptr);
	void* Memory = GCurrentCompileSession->AllocateDataItem(HandleId, Size, Alignment, Type);
	GCurrentCompileContext->NotifyHandleAllocated(HandleId);
	return Memory;
}
