// Copyright Epic Games, Inc. All Rights Reserved.

#include "CompileContextImpl.h"

#include "CompileSession.h"
#include "Fiber.h"

#include "Logging/LogMacros.h"
#include "Misc/AssertionMacros.h"
#include "Templates/UnrealTemplate.h"

DEFINE_LOG_CATEGORY_STATIC(LogVerseCompileContext, Display, All);

FCompileContext::FCompileContext(ICompileSession& InSession, const FIoHash& InQueryIdentity)
	: Session(InSession)
	, QueryIdentity(InQueryIdentity)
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

void FCompileContext::NotifyHandleOpened(const FIoHash& Identity, const FDataItemType* ReaderType)
{
	if (ReaderType != nullptr)
	{
		OpenedTypes.AddUnique(ReaderType);
	}

	if (!OpenedHandles.ContainsByPredicate([&Identity](const FOpenedHandle& Opened) { return Opened.Identity == Identity; }))
	{
		OpenedHandles.Add(FOpenedHandle{Identity, Session.GetDataItemContentHash(Identity)});
	}
}

void FCompileContext::FinalizeHandle(const FIoHash& Identity, void* Object, const FDataItemType* Type)
{
	CheckProducesHandle(Identity);
	Session.FinalizeDataItem(Identity, Object, Type);
	FilledIdentities.Add(Identity);
}

void FCompileContext::FinalizeHandleBytes(const FIoHash& Identity, TArray64<uint8>&& Bytes)
{
	CheckProducesHandle(Identity);
	Session.FinalizeDataItemBytes(Identity, MoveTemp(Bytes));
	FilledIdentities.Add(Identity);
}

void FCompileContext::FinalizeHandleEmpty(const FIoHash& Identity)
{
	CheckProducesHandle(Identity);
	Session.FinalizeEmptyDataItem(Identity);
	FilledIdentities.Add(Identity);
}

void FCompileContext::FinalizeHandleForward(const FIoHash& Identity, const FIoHash& Target)
{
	CheckProducesHandle(Identity);
	Session.ForwardDataItem(Identity, Target);
	FilledIdentities.Add(Identity);
}

FIoHash FCompileContext::CreateHandleIdentity()
{
	const FIoHash Identity = MakeHandleIdentity(QueryIdentity, NumHandles);
	Session.CreateDataItem(Identity, QueryIdentity);
	++NumHandles;
	return Identity;
}

void FCompileContext::CheckProducesHandle(const FIoHash& Identity) const
{
	const bool bProduces = Session.GetDataItemProducingQuery(Identity) == QueryIdentity;
	if (!bProduces)
	{
		// Logged first: a failed check prints nothing in this host.
		UE_LOGF(LogVerseCompileContext, Error, "Handle %ls was finalized or forwarded by a query that does not produce it.", *LexToString(Identity));
	}
	check(bProduces);
}

void FCompileContext::Suspend(const TCompileHandleUntyped& WaitingOnHandle)
{
	check(!WaitingOnHandle.Identity.IsZero());

	const bool bWaitsOnItself = Session.GetDataItemProducingQuery(WaitingOnHandle.Identity) == QueryIdentity;
	if (bWaitsOnItself)
	{
		// Logged first: a failed check prints nothing in this host.
		UE_LOGF(LogVerseCompileContext, Error, "A query read handle %ls, which it produces and has not finalized.", *LexToString(WaitingOnHandle.Identity));
	}
	check(!bWaitsOnItself);

	WaitingOnIdentity = WaitingOnHandle.Identity;
	FFiber::Suspend();
}
