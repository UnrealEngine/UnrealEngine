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

void FCompileContext::NotifyHandleAllocated(const FIoHash& Identity)
{
	AllocatedIdentities.Add(Identity);
}

void FCompileContext::NotifyHandleOpened(const FIoHash& Identity)
{
	if (!OpenedHandles.ContainsByPredicate([&Identity](const FOpenedHandle& Opened) { return Opened.Identity == Identity; }))
	{
		OpenedHandles.Add(FOpenedHandle{Identity, Session.GetDataItemContentHash(Identity)});
	}
}

void FCompileContext::FinalizeHandle(const FIoHash& Identity)
{
	const int32 NumRemoved = AllocatedIdentities.RemoveSingleSwap(Identity);
	checkf(NumRemoved == 1, TEXT("Handle %ls was finalized twice, or by a query that did not allocate it."), *LexToString(Identity));

	Session.FinalizeDataItem(Identity);
	FilledIdentities.Add(Identity);
}

void FCompileContext::FinalizeEmptyHandle(const FIoHash& Identity)
{
	Session.FinalizeEmptyDataItem(Identity);
	FilledIdentities.Add(Identity);
}

void FCompileContext::FinalizeAllocatedHandles()
{
	for (const FIoHash& Identity : AllocatedIdentities)
	{
		Session.FinalizeDataItem(Identity);
		FilledIdentities.Add(Identity);
	}
	AllocatedIdentities.Reset();
}

void FCompileContext::Suspend(const TCompileHandleUntyped& WaitingOnHandle)
{
	check(!WaitingOnHandle.Identity.IsZero());
	checkf(!AllocatedIdentities.Contains(WaitingOnHandle.Identity), TEXT("A query read handle %ls, which it allocated and has not finalized."), *LexToString(WaitingOnHandle.Identity));
	WaitingOnIdentity = WaitingOnHandle.Identity;
	FFiber::Suspend();
}
