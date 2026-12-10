// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "QueryEngine/QueryContextImpl.h"

#include "QueryEngine/Fiber.h"
#include "QueryEngine/QueryHandleIdentity.h"
#include "QueryEngine/QuerySession.h"

#include "HAL/UnrealMemory.h"
#include "Logging/LogMacros.h"
#include "Misc/AssertionMacros.h"
#include "Templates/UnrealTemplate.h"

DEFINE_LOG_CATEGORY_STATIC(LogVerseQueryContext, Display, All);

FQueryContext::FQueryContext(IQuerySession& InSession, const FIoHash& InQueryIdentity, const FQueryRegistration& InRegistration)
	: Session(InSession)
	, QueryIdentity(InQueryIdentity)
	, Registration(InRegistration)
{
	CreatedHandles.Add(MakeHandleIdentity(QueryIdentity, 0));
}

FQueryContext::~FQueryContext()
{
	DestroyQueryData();
}

const void* FQueryContext::GetQueryData(const FDataItemType* Type)
{
	for (const FLoadedQueryData& Loaded : LoadedQueryData)
	{
		if (Loaded.Type == Type)
		{
			return Loaded.Object;
		}
	}

	void* Object = Type->Load(Registration.GetDataBytes(Type));
	check(Object != nullptr);
	LoadedQueryData.Add(FLoadedQueryData{Type, Object});
	return Object;
}

void FQueryContext::DestroyQueryData()
{
	for (const FLoadedQueryData& Loaded : LoadedQueryData)
	{
		Loaded.Type->Destroy(Loaded.Object);
		FMemory::Free(Loaded.Object);
	}
	LoadedQueryData.Reset();
}

IQueryFileSystem& FQueryContext::GetFileSystem()
{
	return Session.GetFileSystem();
}

IQuerySession& FQueryContext::GetSession()
{
	return Session;
}

void FQueryContext::NotifyHandleOpened(const FIoHash& Identity, const FDataItemType* ReaderType, bool bReadsContent)
{
	if (ReaderType != nullptr)
	{
		OpenedTypes.AddUnique(ReaderType);
	}

	FOpenedHandle* Opened = OpenedHandles.FindByPredicate([&Identity](const FOpenedHandle& Opened) { return Opened.Identity == Identity; });
	if (Opened == nullptr)
	{
		Opened = &OpenedHandles.Add_GetRef(FOpenedHandle{Identity, Session.GetDataItemContentHash(Identity)});
	}
	
	if (bReadsContent)
	{
		Opened->bDependsOnContent = true;
	}
	else
	{
		Opened->bDependsOnEmptiness = true;
	}
}

void FQueryContext::FinalizeHandle(const FIoHash& Identity, void* Object, const FDataItemType* Type)
{
	CheckProducesHandle(Identity);
	Session.FinalizeDataItem(Identity, Object, Type);
	FilledIdentities.Add(Identity);
}

void FQueryContext::FinalizeHandleBytes(const FIoHash& Identity, TArray64<uint8>&& Bytes)
{
	CheckProducesHandle(Identity);
	Session.FinalizeDataItemBytes(Identity, MoveTemp(Bytes));
	FilledIdentities.Add(Identity);
}

void FQueryContext::FinalizeHandleEmpty(const FIoHash& Identity)
{
	CheckProducesHandle(Identity);
	Session.FinalizeEmptyDataItem(Identity);
	FilledIdentities.Add(Identity);
}

void FQueryContext::FinalizeHandleForward(const FIoHash& Identity, const FIoHash& Target)
{
	CheckProducesHandle(Identity);
	Session.ForwardDataItem(Identity, Target);
	FilledIdentities.Add(Identity);
}

FIoHash FQueryContext::CreateHandleIdentity()
{
	const FIoHash Identity = MakeHandleIdentity(QueryIdentity, NextHandleIndex);
	Session.CreateDataItem(Identity, QueryIdentity);
	++NextHandleIndex;
	CreatedHandles.Add(Identity);
	return Identity;
}

FIoHash FQueryContext::CreateKeyedHandleIdentity(FMemoryView Key)
{
	const FIoHash Identity = MakeKeyedHandleIdentity(QueryIdentity, Key);
	checkf(!KeyedHandles.Contains(Identity), TEXT("Query %hs made two handles with one key, %s."), Registration.Name, *LexToString(Identity));
	Session.CreateDataItem(Identity, QueryIdentity);
	KeyedHandles.Add(Identity);
	CreatedHandles.Add(Identity);
	return Identity;
}

void FQueryContext::CheckProducesHandle(const FIoHash& Identity) const
{
	checkf(Session.GetDataItemProducingQuery(Identity) == QueryIdentity, TEXT("Handle %s was finalized or forwarded by a query that does not produce it."), *LexToString(Identity));
}

void FQueryContext::Suspend(const TQueryHandleUntyped& WaitingOnHandle)
{
	check(!WaitingOnHandle.Identity.IsZero());

	checkf(Session.GetDataItemProducingQuery(WaitingOnHandle.Identity) != QueryIdentity, TEXT("A query read handle %s, which it produces and has not finalized."), *LexToString(WaitingOnHandle.Identity));

	WaitingOnIdentity = WaitingOnHandle.Identity;
	FFiber::Suspend();
}
