// Copyright Epic Games, Inc. All Rights Reserved.

#include "WasmPlatformHttp.h"
#include "WasmEventLoopHttpThread.h"
#include "WasmHttp.h"

FHttpManager* FWasmPlatformHttp::CreatePlatformHttpManager()
{
	return new FWasmHttpManager();
}

IHttpRequest* FWasmPlatformHttp::ConstructRequest()
{
	return new FWasmHttpRequest();
}
