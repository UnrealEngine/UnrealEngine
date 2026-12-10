// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "CoreMinimal.h"
#include "Serialization/BulkData.h"
#include "Serialization/DerivedData.h"

#define UE_API RENDERASSETS_API

/**
 * A 2D texture mip-map.
 */
struct FTexture2DMipMap
{
	/** Reference to the data for the mip if it can be streamed. */
	UE::FDerivedData DerivedData;
	/** Stores the data for the mip when it is loaded. */
	FByteBulkData BulkData;

	/** Width of the mip-map. */
	uint16 SizeX = 0;
	/** Height of the mip-map. */
	uint16 SizeY = 0;
	/** Depth of the mip-map. This also holds array size. It's thunked through to FStreamableTextureResource::SizeZ and is not used for cubemap arrays or cubemaps */
	uint16 SizeZ = 0;

	PRAGMA_DISABLE_DEPRECATION_WARNINGS
	FTexture2DMipMap() = default;
	FTexture2DMipMap(uint32 InSizeX, uint32 InSizeY, uint32 InSizeZ = 0)
		: SizeX((uint16)InSizeX), SizeY((uint16)InSizeY), SizeZ((uint16)InSizeZ)
	{
		if (InSizeX > 0xFFFF || InSizeY > 0xFFFF || InSizeZ > 0xFFFF)
		{
			LowLevelFatalError(TEXT("texture mip size doesn't fit in 16 bits! %ux%ux%u"), InSizeX, InSizeY, InSizeZ);
		}
	}
	FTexture2DMipMap(FTexture2DMipMap&&) = default;
	FTexture2DMipMap(const FTexture2DMipMap&) = default;
	FTexture2DMipMap& operator=(FTexture2DMipMap&&) = default;
	FTexture2DMipMap& operator=(const FTexture2DMipMap&) = default;
	~FTexture2DMipMap() = default;
	PRAGMA_ENABLE_DEPRECATION_WARNINGS

	/** Serialization. */
	UE_API void Serialize(FArchive& Ar, UObject* Owner, int32 MipIndex, bool bSerializeMipData);

#if WITH_EDITORONLY_DATA
	/** The file region type appropriate for the pixel format of this mip-map. */
	EFileRegionType FileRegionType = EFileRegionType::None;

	UE_DEPRECATED(5.1, "Use DerivedData.HasData().")
	bool bPagedToDerivedData = false;

	/** Whether this mip-map is stored in the derived data cache. */
	inline bool IsPagedToDerivedData() const { return DerivedData.HasData(); }

	/** Place mip-map data in the derived data cache associated with the provided key. */
	int64 StoreInDerivedDataCache(FStringView Key, FStringView Name, bool bReplaceExisting);
#endif // #if WITH_EDITORONLY_DATA
};

#undef UE_API
