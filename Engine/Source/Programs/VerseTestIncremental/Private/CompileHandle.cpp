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
	const void* DataItem = GCurrentCompileSession->GetDataItem(HandleId);

	// Suspend until filled. The context is only null for the host, which gets null instead.
	if (DataItem == nullptr && GCurrentCompileContext != nullptr)
	{
		GCurrentCompileContext->Suspend(*this);
		DataItem = GCurrentCompileSession->GetDataItem(HandleId);
		check(DataItem != nullptr);
	}

	return DataItem;
}

void* TCompileHandleUntyped::AllocateUntyped(uint64 Size, uint64 Alignment, void (*Destroy)(void*)) const
{
	check(HandleId != 0);
	check(GCurrentCompileSession != nullptr);
	check(GCurrentCompileContext != nullptr);
	void* Memory = GCurrentCompileSession->AllocateDataItem(HandleId, Size, Alignment, Destroy);
	GCurrentCompileContext->NotifyHandleFilled(HandleId);
	return Memory;
}
