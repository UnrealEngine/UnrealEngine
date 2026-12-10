// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Containers/ArrayView.h"
#include "Containers/UnrealString.h"
#include "HAL/Platform.h"

class ITargetPlatform;
namespace UE::Cook { class FCookDirector; }

#define UE_API COOKER_API

namespace UE::Cook
{

class ICookHost;

/** Cooks the platforms by the book. Params is the command line of the cook commandlet and holds the options of the cook. */
UE_API bool RunCookByTheBook(ICookHost& Host, const FString& Params, TConstArrayView<ITargetPlatform*> Platforms);

/** Cooks as a worker of the coordinator that started the process. */
UE_API bool RunCookWorker(ICookHost& Host, const FString& Params);

/** Collects garbage if the results of a tick of the server ask for it. */
UE_API void ConditionalCollectGarbage(uint32 TickResults, FCookDirector& Cooker, bool bPartialGC);

} // namespace UE::Cook

#undef UE_API
