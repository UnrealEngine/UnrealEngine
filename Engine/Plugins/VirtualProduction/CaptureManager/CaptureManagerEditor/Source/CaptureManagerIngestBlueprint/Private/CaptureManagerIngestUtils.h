// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Templates/Function.h"

namespace UE::CaptureManager::Ingest::Private
{

/**
 * When set, UCaptureManagerIngestAsyncResult calls this instead of UCaptureManagerIngestBlueprintLibrary::CancelIngest
 * to cancel an ingest. For tests, which put back the previous value when done.
 */
TFunction<bool(int32)>& GetCancelIngestOverride();

}
