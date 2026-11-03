// Copyright Epic Games, Inc. All Rights Reserved.
// web-lanes-0: texture copies and uploads (lane C1, Docs/Plans/browser-lanes.md 5). The lane declares its helpers here.

#pragma once

#include "WebGPUContext.h"

namespace UE::WebGPU
{
	/** Executor: uploads one subresource of tightly packed rows */
	void UploadSubresource(FWebGPUTexture* Texture, uint32 MipIndex, uint32 Layer, FIntVector Offset, FIntVector Size, const uint8* Data, uint32 RowPitch, uint32 RowsPerImage);
}
