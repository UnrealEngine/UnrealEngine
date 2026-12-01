// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CompileHandle.h"
#include "CompileSession.h"

#include "Containers/Array.h"
#include "HAL/Platform.h"
#include "Templates/UnrealTemplate.h"

#include "uLang/Common/Text/UTF8String.h"

class ICompileContext;
class ICompileFileSystem;
class ICompileSession;
struct FDirectoryListing;

extern ICompileContext* GCurrentCompileContext;

class ICompileContext
{
public:
	virtual ~ICompileContext() = default;

	/**
	 * Asks for the output of a sub-query. If it is queued, it runs after the calling query returns or suspends.
	 * See ICompileSession::RequestQuery.
	 */
	template <typename... TParams, typename... TArgs>
	auto Execute(void (*Function)(ICompileContext&, TParams...), TArgs&&... Args)
	{
		return GetSession().RequestQuery(Function, Forward<TArgs>(Args)...);
	}

	template <typename T>
	TOutputHandle<T> CreateHandle()
	{
		TOutputHandle<T> Handle;
		Handle.Identity = CreateHandleIdentity();
		return Handle;
	}

	// Bytes of the file at its current hash, empty if it cannot be opened. Does not suspend.
	TCompileHandleUntyped ReadFile(const uLang::CUTF8String& Path);

	// Entries of the directory at its current hash, empty if it cannot be enumerated. Does not suspend.
	TCompileHandle<FDirectoryListing> ListDirectory(const uLang::CUTF8String& Path, bool bRecurse);

	virtual ICompileFileSystem& GetFileSystem() = 0;

	virtual ICompileSession& GetSession() = 0;

	/** The query read the handle, which is finalized. ReaderType is the type it read the value as, null if it did not read a typed value. */
	virtual void NotifyHandleOpened(const FIoHash& Identity, const FDataItemType* ReaderType) = 0;

	/** See ICompileSession::FinalizeDataItem. */
	virtual void FinalizeHandle(const FIoHash& Identity, void* Object, const FDataItemType* Type) = 0;
	virtual void FinalizeHandleBytes(const FIoHash& Identity, TArray64<uint8>&& Bytes) = 0;
	virtual void FinalizeHandleEmpty(const FIoHash& Identity) = 0;
	virtual void FinalizeHandleForward(const FIoHash& Identity, const FIoHash& Target) = 0;

	virtual void Suspend(const TCompileHandleUntyped& WaitingOnHandle) = 0;

protected:
	/** Makes the slot of the query's next handle. */
	virtual FIoHash CreateHandleIdentity() = 0;
};
