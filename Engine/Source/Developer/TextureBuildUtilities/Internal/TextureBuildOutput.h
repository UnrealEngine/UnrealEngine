// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Containers/StringFwd.h"
#include "CoreTypes.h"
#include "Interfaces/ITextureFormat.h"
#include "Memory/CompositeBuffer.h"
#include "Memory/SharedBuffer.h"
#include "Templates/FunctionFwd.h"

namespace UE::TextureBuildUtilities
{

/** All texture builds output (at least) these values. */
struct FTextureBuildOutput
{
	FEncodedTextureDescription TextureDescription;
	FEncodedTextureExtendedData TextureExtendedData;
	FTextureEngineParameters EngineParameters;
	FEncodedTextureDescription::FSharedBufferMipChain MipBuffers;

	// Cache these values since we always need them
	int32 NumStreamingMips = 0;
	int32 NumEncodedMips = 0;

	// Pass-thru values.
	FCompositeBuffer CPUCopyImageInfo;
	FSharedBuffer CPUCopyRawData;
};

/** Calls Visitor with the name and the data of each value that a texture build outputs. */
TEXTUREBUILDUTILITIES_API void VisitTextureBuildOutputValues(
	const FTextureBuildOutput& Output,
	TFunctionRef<void (FUtf8StringView Name, const FCompositeBuffer& Data)> Visitor);

} // UE::TextureBuildUtilities
