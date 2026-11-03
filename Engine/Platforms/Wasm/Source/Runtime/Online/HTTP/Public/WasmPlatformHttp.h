// Copyright Epic Games, Inc. All Rights Reserved.
// w161 (Docs/Plans/browser-port.md P5.3): the generic platform HTTP (the game makes no requests; HttpModule creates
// FNullHttpRequest because of [HTTP] bUseNullHttp=true).

#pragma once

#include "GenericPlatform/GenericPlatformHttp.h"

typedef FGenericPlatformHttp FPlatformHttp;
