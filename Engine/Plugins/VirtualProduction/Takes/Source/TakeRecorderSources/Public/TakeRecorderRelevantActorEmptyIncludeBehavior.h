// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "CoreTypes.h"
#include "Misc/CoreMiscDefines.h"
#include "UObject/ObjectMacros.h"

#include "TakeRecorderRelevantActorEmptyIncludeBehavior.generated.h"

/** What a Relevant Actor source does when its include class set is empty. */
UENUM(meta = (DevelopmentStatus = "Experimental"))
enum class UE_EXPERIMENTAL(6.0, "Take Recorder Relevancy is experimental and may change in a future release.") ETakeRecorderRelevantActorEmptyIncludeBehavior : uint8
{
	/** No actor is a candidate. */
	RecordNothing,

	/** Every class not excluded is a candidate. */
	RecordEverything
};
