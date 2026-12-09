// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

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
