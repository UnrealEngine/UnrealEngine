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

void FCompileContext::NotifyHandleFilled(uint64 HandleId)
{
	FilledHandleIds.Add(HandleId);
}

void FCompileContext::Suspend(const TCompileHandleUntyped& WaitingOnHandle)
{
	check(WaitingOnHandle.HandleId != 0);
	WaitingOnHandleId = WaitingOnHandle.HandleId;
	FFiber::Suspend();
}
