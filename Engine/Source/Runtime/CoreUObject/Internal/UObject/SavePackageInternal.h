// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

// SavePackageInternal.h - Package save functions for use by other engine modules but not by game modules.

#pragma once

#include "Async/EventCount.h"

namespace UE::SavePackageUtilities
{

/**
 * Notified each time an InnerSave finishes and its EndSave has been queued on UPackage::GetAsyncSavePipe(). In the save
 * paths that use the pipe, that is the only way work reaches it from off the game thread, so a pipe drainer can sleep
 * on this instead of spinning. Take the wait token before pumping the pipe so a notification between the pump and the
 * wait is not missed.
 */
COREUOBJECT_API UE::FEventCount& GetAsyncSavePipeWorkEvent();

} // namespace UE::SavePackageUtilities
