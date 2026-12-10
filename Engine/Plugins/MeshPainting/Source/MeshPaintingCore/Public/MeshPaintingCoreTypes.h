// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "CoreTypes.h"
#include "Templates/Requires.h"

#include <type_traits>

#define UE_API MESHPAINTINGCORE_API

class UTexture;

/** Structure used to house and compare Texture and UV channel pairs */
struct FPaintableTexture
{
	UTexture*	Texture;
	int32		UVChannelIndex;
	bool		bIsMeshTexture;

	FPaintableTexture()
		: Texture(nullptr)
		, UVChannelIndex(0)
		, bIsMeshTexture(false)
	{}

	template <
		typename T
		UE_REQUIRES(std::is_convertible_v<T, UTexture*>)
	>
	FPaintableTexture(T InTexture = nullptr, uint32 InUVChannelIndex = 0, bool bInIsMeshTexture = false)
		: Texture(InTexture)
		, UVChannelIndex(InUVChannelIndex)
		, bIsMeshTexture(bInIsMeshTexture)
	{}

	/** Overloaded equality operator for use with TArrays Contains method. */
	bool operator==(const FPaintableTexture& rhs) const
	{
		return Texture == rhs.Texture && UVChannelIndex == rhs.UVChannelIndex && bIsMeshTexture == rhs.bIsMeshTexture;
	}
};

namespace UE::MeshPaintingCore
{
	/** Largest source bytes per pixel a texture can have to be painted. Matches UTexturePaintToolset::GetTempUncompressedTexturePixelFormat. */
	UE_API int32 GetMaxSupportedBytesPerPixelForPainting();
}

#undef UE_API
