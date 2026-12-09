// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

struct FWineHostInfo;

/**
 * Platform information for code that runs while a crash is being reported. Each function returns information that
 * normal startup has already collected, or an empty result if collection hasn't finished. None of them block, do I/O
 * or allocate, so they're safe to call from the crash-reporting thread even if the crashed thread was collecting the
 * same information.
 */
namespace UE::Core::Private::CrashSafePlatformInfo
{

/** Returns the result of FWindowsPlatformMisc::GetWineHostInfo once it has been collected, or nullptr until then. */
const FWineHostInfo* GetWineHostInfo();

} // namespace UE::Core::Private::CrashSafePlatformInfo
