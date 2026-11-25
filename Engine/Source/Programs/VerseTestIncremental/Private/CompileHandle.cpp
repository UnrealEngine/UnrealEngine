// Copyright Epic Games, Inc. All Rights Reserved.

#include "CompileHandle.h"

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
	return GCurrentCompileSession->GetDataItem(HandleId);
}

void* TCompileHandleUntyped::AllocateUntyped(uint64 Size, uint64 Alignment, void (*Destroy)(void*)) const
{
	check(HandleId != 0);
	check(GCurrentCompileSession != nullptr);
	return GCurrentCompileSession->AllocateDataItem(HandleId, Size, Alignment, Destroy);
}
