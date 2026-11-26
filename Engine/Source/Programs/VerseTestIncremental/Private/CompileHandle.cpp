// Copyright Epic Games, Inc. All Rights Reserved.

#include "CompileHandle.h"

#include "CompileContext.h"
#include "CompileSession.h"

#include "Misc/AssertionMacros.h"

ICompileSession* GCurrentCompileSession = nullptr;

const void* TCompileHandleUntyped::GetUntyped() const
{
	if (HandleId == 0)
	{
		return nullptr;
	}

	check(GCurrentCompileSession != nullptr);

	if (GCurrentCompileSession->GetDataItemState(HandleId) != EDataItemState::Finalized)
	{
		// The context is only null for the host, which cannot suspend.
		checkf(GCurrentCompileContext != nullptr, TEXT("Handle %llu was read by the host before it was finalized."), HandleId);
		GCurrentCompileContext->Suspend(*this);
	}

	return GCurrentCompileSession->GetDataItem(HandleId);
}

void* TCompileHandleUntyped::AllocateUntyped(uint64 Size, uint64 Alignment, void (*Destroy)(void*)) const
{
	check(HandleId != 0);
	check(GCurrentCompileSession != nullptr);
	check(GCurrentCompileContext != nullptr);
	void* Memory = GCurrentCompileSession->AllocateDataItem(HandleId, Size, Alignment, Destroy);
	GCurrentCompileContext->NotifyHandleAllocated(HandleId);
	return Memory;
}

void TCompileHandleUntyped::FinalizeUntyped() const
{
	check(HandleId != 0);
	check(GCurrentCompileContext != nullptr);
	GCurrentCompileContext->FinalizeHandle(HandleId);
}
