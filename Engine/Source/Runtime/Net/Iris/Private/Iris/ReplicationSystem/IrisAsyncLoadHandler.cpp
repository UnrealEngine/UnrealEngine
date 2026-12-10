// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Iris/ReplicationSystem/IrisAsyncLoadHandler.h"

#include "Misc/AssertionMacros.h"

namespace UE::Net
{

IIrisAsyncLoadHandler* FIrisAsyncLoadHandlerRegistry::Handler = nullptr;

void FIrisAsyncLoadHandlerRegistry::RegisterHandler(IIrisAsyncLoadHandler* InHandler)
{
	// A single handler is supported, registered once at module startup before any ReplicationSystem exists.
	ensureMsgf(Handler == nullptr || Handler == InHandler,
		TEXT("An IIrisAsyncLoadHandler is already registered; only one is supported."));
	Handler = InHandler;
}

void FIrisAsyncLoadHandlerRegistry::UnregisterHandler(IIrisAsyncLoadHandler* InHandler)
{
	if (Handler == InHandler)
	{
		Handler = nullptr;
	}
}

IIrisAsyncLoadHandler* FIrisAsyncLoadHandlerRegistry::GetHandler()
{
	return Handler;
}

} // namespace UE::Net
