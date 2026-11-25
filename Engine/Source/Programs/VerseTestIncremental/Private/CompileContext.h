// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CompileHandle.h"
#include "CompileSession.h"

#include "HAL/Platform.h"
#include "Templates/UnrealTemplate.h"

class ICompileContext;
class ICompileFileSystem;
class ICompileSession;

extern ICompileContext* GCurrentCompileContext;

class ICompileContext
{
public:
	virtual ~ICompileContext() = default;

	/** Queues a sub-query. It runs after the calling query returns or suspends. */
	template <typename TOut, typename... TParams, typename... TArgs>
	TCompileHandle<TOut> Execute(void (*Function)(ICompileContext&, TOutputHandle<TOut>, TParams...), TArgs&&... Args)
	{
		return GetSession().RecordQuery(Function, Forward<TArgs>(Args)...);
	}

	virtual ICompileFileSystem& GetFileSystem() = 0;

	virtual ICompileSession& GetSession() = 0;
};
