// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Misc/Build.h"

// Validation that a verse asset's path stays put once a consumer holds a snapshot of its resolution
// (see UVerseAssetPtr::RegisterSnapshotConsumer). Follows the ensure availability unless a target or module definition pins it.
#ifndef WITH_VERSE_ASSET_PATH_CHECKS
#define WITH_VERSE_ASSET_PATH_CHECKS DO_ENSURE
#endif // WITH_VERSE_ASSET_PATH_CHECKS
