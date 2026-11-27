// Copyright Epic Games, Inc. All Rights Reserved.

#include "CompileContextImpl.h"

#include "CompileSession.h"
#include "Fiber.h"

#include "Misc/AssertionMacros.h"

FCompileContext::FCompileContext(ICompileSession& InSession)
	: Session(InSession)
{
}

ICompileFileSystem& FCompileContext::GetFileSystem()
{
	return Session.GetFileSystem();
}

ICompileSession& FCompileContext::GetSession()
{
	return Session;
}

void FCompileContext::NotifyHandleAllocated(uint64 HandleId)
{
	AllocatedHandleIds.Add(HandleId);
}

void FCompileContext::FinalizeHandle(uint64 HandleId)
{
	const int32 NumRemoved = AllocatedHandleIds.RemoveSingleSwap(HandleId);
	checkf(NumRemoved == 1, TEXT("Handle %llu was finalized twice, or by a query that did not allocate it."), HandleId);

	Session.FinalizeDataItem(HandleId);
	FilledHandleIds.Add(HandleId);
}

void FCompileContext::FinalizeEmptyHandle(uint64 HandleId)
{
	Session.FinalizeEmptyDataItem(HandleId);
	FilledHandleIds.Add(HandleId);
}

void FCompileContext::FinalizeAllocatedHandles()
{
	for (const uint64 HandleId : AllocatedHandleIds)
	{
		Session.FinalizeDataItem(HandleId);
		FilledHandleIds.Add(HandleId);
	}
	AllocatedHandleIds.Reset();
}

void FCompileContext::Suspend(const TCompileHandleUntyped& WaitingOnHandle)
{
	check(WaitingOnHandle.HandleId != 0);
	checkf(!AllocatedHandleIds.Contains(WaitingOnHandle.HandleId), TEXT("A query read handle %llu, which it allocated and has not finalized."), WaitingOnHandle.HandleId);
	WaitingOnHandleId = WaitingOnHandle.HandleId;
	FFiber::Suspend();
}
