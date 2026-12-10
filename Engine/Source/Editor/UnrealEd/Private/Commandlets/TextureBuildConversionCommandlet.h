// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Commandlets/Commandlet.h"
#include "UObject/ObjectMacros.h"

#include "TextureBuildConversionCommandlet.generated.h"

/**
 * Prepares for and checks a conversion of texture caching from the legacy texture cache to texture build functions.
 *
 * -Copy copies the legacy cache data of the textures named in a cache replay to the build cache records that a cook
 * using texture build functions asks for, so that such a cook finds the same bytes that the legacy build cooked with.
 *
 * -Verify builds textures from scratch with the legacy build and with their build functions and reports the ones that differ. It refuses to run
 * against anything but an empty standalone local cache.
 *
 * With a replay, both process only the legacy cache keys that the replay contains, load the maps whose actors hold the
 * textures that do not load by path, and fail when a key of the replay has no texture.
 *
 * Arguments:
 *   -TargetPlatform=<A+B>   The platforms to process textures for.
 *   -Replay=<Path;Path>     Cache replay files, or directories to search for them, that name the textures to process.
 *                           Required for -Copy, which copies only the legacy cache keys that the replays contain.
 *                           Without it, -Verify processes every texture in the asset registry.
 *   -Textures=<Path+Path>   Process these textures instead of the ones that the replays or the asset registry name.
 *   -SampleRate=<Percent>   Process this percentage of the textures, chosen by a hash of their path. Default is 100.
 *   -FirstTexture=<Index>   Start at this position in the sorted list of textures, to split a long run. Default is 0.
 *   -MaxTextures=<Count>    Process at most this many textures.
 *   -Overwrite              With -Copy, replace build cache records that differ from the legacy cache.
 */
UCLASS()
class UTextureBuildConversionCommandlet : public UCommandlet
{
	GENERATED_BODY()

private:
	virtual int32 Main(const FString& Params) override;
};
