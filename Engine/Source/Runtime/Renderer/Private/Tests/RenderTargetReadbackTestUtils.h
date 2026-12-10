// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "RenderGraphBuilder.h"
#include "RenderGraphUtils.h"
#include "RenderingThread.h"
#include "RHICommandList.h"
#include "RHIGPUReadback.h"
#include "TextureResource.h"

#if WITH_DEV_AUTOMATION_TESTS

namespace UE::Renderer::Tests
{
	/**
	 * Reads an 8-bit RGBA or BGRA render target back through a graph copy pass, which transitions the texture for the copy.
	 * Pixels keep the texture's channel order. Returns nothing for other formats. Blocks until the GPU is idle.
	 */
	inline TArray<FColor> ReadBackRenderTarget8Bit(FTextureRenderTargetResource& Resource)
	{
		TArray<FColor> Pixels;
		ENQUEUE_RENDER_COMMAND(ReadBackRenderTarget8BitForTest)([&Resource, &Pixels](FRHICommandListImmediate& RHICmdList)
		{
			FRHITexture* Texture = Resource.GetShaderResourceTexture();
			const EPixelFormat Format = Texture ? Texture->GetFormat() : PF_Unknown;
			if (Format != PF_B8G8R8A8 && Format != PF_R8G8B8A8)
			{
				return;
			}

			FRHIGPUTextureReadback Readback(TEXT("ReadBackRenderTarget8BitForTest"));
			{
				FRDGBuilder GraphBuilder(RHICmdList);
				AddEnqueueCopyPass(GraphBuilder, &Readback, RegisterExternalTexture(GraphBuilder, Texture, TEXT("ReadBackRenderTarget8BitForTest")));
				GraphBuilder.Execute();
			}
			RHICmdList.SubmitAndBlockUntilGPUIdle();

			const FIntPoint Size = Resource.GetSizeXY();
			int32 RowPitchInPixels = 0;
			const FColor* Data = static_cast<const FColor*>(Readback.Lock(RowPitchInPixels));
			Pixels.Reserve(Size.X * Size.Y);
			for (int32 Y = 0; Y < Size.Y; ++Y)
			{
				Pixels.Append(Data + Y * RowPitchInPixels, Size.X);
			}
			Readback.Unlock();
		});
		FlushRenderingCommands();
		return Pixels;
	}
}

#endif // WITH_DEV_AUTOMATION_TESTS
