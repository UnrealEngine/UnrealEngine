// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CompileHandle.h"
#include "CompileSession.h"

#include "HAL/Platform.h"
#include "Templates/UnrealTemplate.h"

#include "uLang/Common/Text/UTF8String.h"

class ICompileContext;
class ICompileFileSystem;
class ICompileSession;

extern ICompileContext* GCurrentCompileContext;

class ICompileContext
{
public:
	virtual ~ICompileContext() = default;

	/**
	 * Asks for the output of a sub-query. If it is queued, it runs after the calling query returns or suspends.
	 * See ICompileSession::RequestQuery.
	 */
	template <typename TOut, typename... TParams, typename... TArgs>
	TCompileHandle<TOut> Execute(void (*Function)(ICompileContext&, TOutputHandle<TOut>, TParams...), TArgs&&... Args)
	{
		return GetSession().RequestQuery(Function, Forward<TArgs>(Args)...);
	}

	// For a query that outputs raw bytes
	template <typename... TParams, typename... TArgs>
	TCompileHandleUntyped Execute(void (*Function)(ICompileContext&, FOutputHandleUntyped, TParams...), TArgs&&... Args)
	{
		return GetSession().RequestQuery(Function, Forward<TArgs>(Args)...);
	}

	// Bytes of the file at its current hash, empty if it cannot be opened. Does not suspend.
	TCompileHandleUntyped ReadFile(const uLang::CUTF8String& Path);

	virtual ICompileFileSystem& GetFileSystem() = 0;

	virtual ICompileSession& GetSession() = 0;

	virtual void NotifyHandleAllocated(const FIoHash& Identity) = 0;

	virtual void FinalizeHandle(const FIoHash& Identity) = 0;

	virtual void FinalizeEmptyHandle(const FIoHash& Identity) = 0;

	virtual void Suspend(const TCompileHandleUntyped& WaitingOnHandle) = 0;
};
