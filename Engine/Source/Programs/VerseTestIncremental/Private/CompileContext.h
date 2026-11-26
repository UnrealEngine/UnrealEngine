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
struct FFileContents;

extern ICompileContext* GCurrentCompileContext;

class ICompileContext
{
public:
	virtual ~ICompileContext() = default;

	template <typename T>
	TOutputHandle<T> CreateOutputHandle()
	{
		return GetSession().template CreateOutputHandle<T>();
	}

	/** Queues a sub-query. It runs after the calling query returns or suspends. */
	template <typename TOut, typename... TParams, typename... TArgs>
	TCompileHandle<TOut> Execute(void (*Function)(ICompileContext&, TOutputHandle<TOut>, TParams...), TArgs&&... Args)
	{
		TOutputHandle<TOut> OutHandle = CreateOutputHandle<TOut>();
		GetSession().RecordQuery(Function, OutHandle, Forward<TArgs>(Args)...);
		return OutHandle;
	}

	template <typename TOut, typename... TParams, typename... TArgs>
	void ExecuteInto(TOutputHandle<TOut> OutHandle, void (*Function)(ICompileContext&, TOutputHandle<TOut>, TParams...), TArgs&&... Args)
	{
		GetSession().RecordQuery(Function, OutHandle, Forward<TArgs>(Args)...);
	}

	// Contents of the file at its current hash. Does not suspend.
	TCompileHandle<FFileContents> ReadFile(const uLang::CUTF8String& Path);

	virtual ICompileFileSystem& GetFileSystem() = 0;

	virtual ICompileSession& GetSession() = 0;

	virtual void NotifyHandleAllocated(uint64 HandleId) = 0;

	virtual void FinalizeHandle(uint64 HandleId) = 0;

	virtual void Suspend(const TCompileHandleUntyped& WaitingOnHandle) = 0;
};
