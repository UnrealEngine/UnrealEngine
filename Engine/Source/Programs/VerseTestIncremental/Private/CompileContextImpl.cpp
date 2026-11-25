// Copyright Epic Games, Inc. All Rights Reserved.

#include "CompileContextImpl.h"

#include "CompileSession.h"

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
