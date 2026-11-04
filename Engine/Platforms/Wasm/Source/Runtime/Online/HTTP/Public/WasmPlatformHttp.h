// Copyright Epic Games, Inc. All Rights Reserved.
// The generic platform HTTP (the game makes no requests; HttpModule creates
// FNullHttpRequest because of [HTTP] bUseNullHttp=true).

#pragma once

#include "GenericPlatform/GenericPlatformHttp.h"

typedef FGenericPlatformHttp FPlatformHttp;
