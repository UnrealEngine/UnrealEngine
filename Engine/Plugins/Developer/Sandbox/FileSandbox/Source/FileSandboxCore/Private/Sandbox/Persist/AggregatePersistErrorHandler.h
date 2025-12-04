// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once 

#include "Algo/ForEach.h"
#include "Containers/Array.h"
#include "IPersistErrorHandler.h"
#include "Misc/NotNull.h"

namespace UE::FileSandboxCore
{
/** Forwards the errors to other error handlers. */
class FAggregatePersistErrorHandler : public IPersistErrorHandler
{
public:
	
	explicit FAggregatePersistErrorHandler(TArray<TNotNull<IPersistErrorHandler*>> InErrorHandlers) : ErrorHandlers(MoveTemp(InErrorHandlers)) {}
	explicit FAggregatePersistErrorHandler(IPersistErrorHandler& InErrorHandler) : ErrorHandlers({ &InErrorHandler }) {}
	
	//~ Begin IPersistErrorHandler Interface
	virtual void HandleError_CheckoutNotAllowed(const TCHAR* InFilename) override
	{
		Algo::ForEach(ErrorHandlers, [&](TNotNull<IPersistErrorHandler*> Handler){ Handler->HandleError_CheckoutNotAllowed(InFilename); });
	}
	virtual void HandleError_Checkout(const TCHAR* InFilename) override
	{
		Algo::ForEach(ErrorHandlers, [&](TNotNull<IPersistErrorHandler*> Handler){ Handler->HandleError_Checkout(InFilename); });
	}
	virtual void HandleError_Revert(const TCHAR* InFilename) override
	{
		Algo::ForEach(ErrorHandlers, [&](TNotNull<IPersistErrorHandler*> Handler){ Handler->HandleError_Revert(InFilename); });
	}
	virtual void HandleError_MarkForAdd(const TCHAR* InFilename) override
	{
		Algo::ForEach(ErrorHandlers, [&](TNotNull<IPersistErrorHandler*> Handler){ Handler->HandleError_MarkForAdd(InFilename); });
	}
	virtual void HandleError_DeleteSCC(const TCHAR* InFilename) override
	{
		Algo::ForEach(ErrorHandlers, [&](TNotNull<IPersistErrorHandler*> Handler){ Handler->HandleError_DeleteSCC(InFilename); });
	}
	virtual void HandleError_MakeWritable(const TCHAR* InFilename) override
	{
		Algo::ForEach(ErrorHandlers, [&](TNotNull<IPersistErrorHandler*> Handler){ Handler->HandleError_MakeWritable(InFilename); });
	}
	virtual void HandleError_MoveFile(const TCHAR* InToFilename, const TCHAR* InFromFilename) override
	{
		Algo::ForEach(ErrorHandlers, [&](TNotNull<IPersistErrorHandler*> Handler){ Handler->HandleError_MoveFile(InToFilename, InFromFilename); });
	}
	virtual void HandleError_DeleteFile(const TCHAR* InFilename) override
	{
		Algo::ForEach(ErrorHandlers, [&](TNotNull<IPersistErrorHandler*> Handler){ Handler->HandleError_DeleteFile(InFilename); });
	}
	//~ End IPersistErrorHandler Interface
	
private:
	
	/** The error handlers to forward the errors to. */
	TArray<TNotNull<IPersistErrorHandler*>> ErrorHandlers;
};
}
