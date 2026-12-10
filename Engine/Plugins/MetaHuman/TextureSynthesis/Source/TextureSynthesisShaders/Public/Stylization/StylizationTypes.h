// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "HAL/Platform.h"
#include "Math/IntPoint.h"
#include "RenderGraphFwd.h"

#define UE_API TEXTURESYNTHESISSHADERS_API

/**
 * Image types shared by the stylization stages. Every stage of the Stylization App's pipeline after synthesis
 * is ported as one or more render-graph compute passes that read and write these
 * images. The images live in structured buffers, one float4 per texel, so that every stage reads neighbors with plain
 * index arithmetic and OpenCV's border rules.
 */
namespace UE::TextureSynthesis::Stylization
{
/** How the floats of an image are to be read. */
enum class EImageValues : uint8
{
	/** Encoded sRGB values in 0 to 1, as the app's float32 stages hold them. Unclipped stages may overshoot. */
	Unit,
	/** Integer byte values 0 to 255 stored exactly in floats, as the app's uint8 images. */
	Bytes,
};

/**
 * An RGB image in a render graph: one float4 per texel in a structured buffer, xyz used. Row-major, row 0 at the top,
 * which is V 0 in the app's images.
 */
struct FRDGImage
{
	FRDGBufferRef Buffer = nullptr;
	FIntPoint Size = FIntPoint::ZeroValue;
	EImageValues Values = EImageValues::Unit;

	UE_API bool IsValid() const;
};

/** A single-channel float image in a render graph, one float per texel. */
struct FRDGScalarImage
{
	FRDGBufferRef Buffer = nullptr;
	FIntPoint Size = FIntPoint::ZeroValue;

	UE_API bool IsValid() const;
};

/** Thread group size of every stylization compute shader, along x and y. */
constexpr uint32 StylizationThreadGroupSize = 8;
}

#undef UE_API
