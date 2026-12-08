// Copyright Epic Games, Inc. All Rights Reserved.

#include "WasmPlatformHttp.h"
#include "WasmHTTP.h"


void FWasmPlatformHttp::Init()
{
}


void FWasmPlatformHttp::Shutdown()
{
}


IHttpRequest* FWasmPlatformHttp::ConstructRequest()
{
	return new FWasmHttpRequest();
}
