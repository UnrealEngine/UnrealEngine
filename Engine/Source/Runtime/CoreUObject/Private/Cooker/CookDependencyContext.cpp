// Copyright Epic Games, Inc. All Rights Reserved.

#include "Cooker/CookDependencyContext.h"

#include "Hash/Blake3.h"

#if WITH_EDITOR

namespace UE::Cook
{
FCookDependencyContext::FCookDependencyContext(void* InHasher,
	TUniqueFunction<void(ELogVerbosity::Type, FString&&)>&& InOnLog,
	TUniqueFunction<void(ELogVerbosity::Type)>&& InOnInvalidated,
	FName InPackageName)
	: OnLog(MoveTemp(InOnLog))
	, OnInvalidated(MoveTemp(InOnInvalidated))
	, PackageName(InPackageName)
	, Hasher(InHasher)
{ }

void FCookDependencyContext::LogError(FString Message)
{
	Log(ELogVerbosity::Error, MoveTemp(Message));
	ReportError();
}

void FCookDependencyContext::LogInvalidated(FString Message)
{
	Log(ELogVerbosity::Display, MoveTemp(Message));
	ReportInvalidated();
}

void FCookDependencyContext::Update(const void* Data, uint64 Size)
{
	FBlake3& Blake3Hasher = *(reinterpret_cast<FBlake3*>(Hasher));
	Blake3Hasher.Update(Data, Size);
}

void FCookDependencyContext::ReportInvalidated()
{
	OnInvalidated(ELogVerbosity::Display);
}

void FCookDependencyContext::ReportError()
{
	OnInvalidated(ELogVerbosity::Error);
}

void FCookDependencyContext::Log(ELogVerbosity::Type Verbosity, FString Message)
{
	for (TUniqueFunction<FString(FString&&)>& Handler : ErrorHandlers)
	{
		Message = Handler(MoveTemp(Message));
	}
	OnLog(Verbosity, MoveTemp(Message));
}

void* FCookDependencyContext::SetHasher(void* NewHasher)
{
	void* Temp = Hasher;
	Hasher = NewHasher;
	return Temp;
}

FCookDependencyContext::FErrorHandlerScope::FErrorHandlerScope(FCookDependencyContext& InContext)
	: Context(InContext)
{ }

FCookDependencyContext::FErrorHandlerScope::~FErrorHandlerScope()
{
	check(!Context.ErrorHandlers.IsEmpty());
	Context.ErrorHandlers.Pop(EAllowShrinking::No);
}

FCookDependencyContext::FErrorHandlerScope FCookDependencyContext::ErrorHandlerScope(
	TUniqueFunction<FString(FString&&)>&& ErrorHandler)
{
	ErrorHandlers.Add(MoveTemp(ErrorHandler));
	// We rely on Copy elision to not move-construct this scope, so that it only calls the destructor once.
	return FErrorHandlerScope(*this);
}
}

#endif //#if WITH_EDITOR
