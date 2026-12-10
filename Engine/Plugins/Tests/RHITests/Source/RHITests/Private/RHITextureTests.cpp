// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "RHITextureTests.h"
#include "Math/RandomStream.h"

bool FRHITextureTests::VerifyTextureContents(const TCHAR* TestName, FRHICommandListImmediate& RHICmdList, FRHITexture* Texture, TFunctionRef<bool(void* Ptr, uint32 MipWidth, uint32 MipHeight, uint32 Width, uint32 Height, uint32 MipIndex, uint32 SliceIndex)> VerifyCallback)
{
	bool bResult = true;
	check(Texture->GetNumSamples() == 1); // @todo - support multi-sampled textures
	{
		FIntVector Size = Texture->GetSizeXYZ();

		for (uint32 MipIndex = 0; MipIndex < Texture->GetNumMips(); ++MipIndex)
		{
			uint32 MipWidth = FMath::Max(Size.X >> MipIndex, 1);
			uint32 MipHeight = FMath::Max(Size.Y >> MipIndex, 1);
			uint32 MipDepth = FMath::Max(Size.Z >> MipIndex, 1);

			const FIntPoint StagingExtent = GetStagingExtent(Texture->GetFormat(), MipWidth, MipHeight);
			const FRHITextureCreateDesc Desc =
				FRHITextureCreateDesc::Create2D(TEXT("FRHITextureTests_StagingTexture"), StagingExtent.X, StagingExtent.Y, Texture->GetFormat())
				.SetFlags(ETextureCreateFlags::CPUReadback)
				.SetInitialState(ERHIAccess::CopyDest);

			for (uint32 Z = 0; Z < MipDepth; ++Z)
			{
				{
					FTextureRHIRef StagingTexture = RHICmdList.CreateTexture(Desc);

					FRHICopyTextureInfo CopyInfo = {};
					CopyInfo.Size = FIntVector(MipWidth, MipHeight, 1);
					CopyInfo.SourceMipIndex = MipIndex;
					if (Texture->GetTexture3D())
					{
						CopyInfo.SourceSliceIndex = 0;
						CopyInfo.SourcePosition.Z = Z;
					}
					else
					{
						CopyInfo.SourceSliceIndex = Z;
					}
					CopyInfo.NumSlices = 1;
					CopyInfo.NumMips = 1;

					RHICmdList.CopyTexture(Texture, StagingTexture, CopyInfo);

					RHICmdList.Transition(FRHITransitionInfo(StagingTexture, ERHIAccess::CopyDest, ERHIAccess::CPURead));

					FGPUFenceRHIRef GPUFence = RHICreateGPUFence(TEXT("ReadbackFence"));
					RHICmdList.WriteGPUFence(GPUFence);

					// @todo - refactor RHI readback API. This shouldn't be necessary
					constexpr bool bFlushResources = true;
					RHICmdList.SubmitAndBlockUntilGPUIdle(bFlushResources);

					int32 Width, Height;
					void* Ptr;
					RHICmdList.MapStagingSurface(StagingTexture, GPUFence, Ptr, Width, Height);

					// For block compressed formats Width is the row pitch in blocks, while MipWidth and MipHeight stay in pixels.
					if (!VerifyCallback(Ptr, MipWidth, MipHeight, Width, Height, MipIndex, Z))
					{
						UE_LOGF(LogRHIUnitTestCommandlet, Error, "Test failed. \"%ls\" - Mip %d, Slice %d", TestName, MipIndex, Z);
						bResult = false;
					}

					RHICmdList.UnmapStagingSurface(StagingTexture);
				}
				RHICmdList.ImmediateFlush(EImmediateFlushType::FlushRHIThreadFlushResources);
			}
		}
	}
	RHICmdList.ImmediateFlush(EImmediateFlushType::FlushRHIThreadFlushResources);

	if (bResult)
	{
		UE_LOGF(LogRHIUnitTestCommandlet, Display, "Test passed. \"%ls\"", TestName);
	}

	return bResult;
}

bool FRHITextureTests::IsBlockCompressed(EPixelFormat Format)
{
	return GPixelFormats[Format].BlockSizeX > 1 || GPixelFormats[Format].BlockSizeY > 1;
}

// Random data that is still a valid encoding, so the texture stays well defined even if a backend decodes it
// (sampling, a decoded copy) instead of copying the blocks raw.
void FRHITextureTests::FillValidBlocks(EPixelFormat Format, uint32 Seed, uint8* Data, uint64 NumBytes)
{
	FRandomStream Random(Seed);
	const uint32 BlockBytes = GPixelFormats[Format].BlockBytes;
	check(NumBytes % BlockBytes == 0);

	for (uint64 ByteIndex = 0; ByteIndex < NumBytes; ++ByteIndex)
	{
		Data[ByteIndex] = (uint8)Random.RandHelper(256);
	}

	// BC1 to BC5 accept every bit pattern. BC6H and BC7 reserve some mode encodings, which decode to zero.
	for (uint64 BlockOffset = 0; BlockOffset < NumBytes; BlockOffset += BlockBytes)
	{
		uint8& ModeByte = Data[BlockOffset];

		if (Format == PF_BC7)
		{
			// The mode is the index of the lowest set bit in the first byte (modes 0-7). A zero byte is reserved.
			const uint32 Mode = Random.RandHelper(8);
			ModeByte = (uint8)((ModeByte & ~((2u << Mode) - 1u)) | (1u << Mode));
		}
		else if (Format == PF_BC6H)
		{
			// Only the two modes without delta-encoded endpoints (0b11110 and 0b00011). Delta modes can overflow
			// into undefined values with random bits, and the remaining 5-bit mode values are reserved.
			const uint8 Mode = Random.RandHelper(2) ? 0b11110 : 0b00011;
			ModeByte = (uint8)((ModeByte & 0b11100000) | Mode);
		}
	}
}

void FRHITextureTests::FillClearBlocks(EPixelFormat Format, uint8* Data, uint64 NumBytes)
{
	FMemory::Memset(Data, 0, NumBytes);

	// An all-zero BC7 block uses the reserved mode, so use mode 0 with zeroed endpoints and indices instead.
	if (Format == PF_BC7)
	{
		const uint32 BlockBytes = GPixelFormats[Format].BlockBytes;
		for (uint64 BlockOffset = 0; BlockOffset < NumBytes; BlockOffset += BlockBytes)
		{
			Data[BlockOffset] = 1;
		}
	}
}

FIntPoint FRHITextureTests::GetStagingExtent(EPixelFormat Format, uint32 MipWidth, uint32 MipHeight)
{
	if (!IsBlockCompressed(Format))
	{
		return FIntPoint(MipWidth, MipHeight);
	}

	// OpenGL cannot copy a partial-block region into a larger level, but accepts non-block-multiple extents, so it stages the exact mip extent.
	if (RHIGetInterfaceType() == ERHIInterfaceType::OpenGL)
	{
		return FIntPoint(MipWidth, MipHeight);
	}

	const FPixelFormatInfo& FormatInfo = GPixelFormats[Format];
	return FIntPoint(
		FMath::DivideAndRoundUp<uint32>(MipWidth, FormatInfo.BlockSizeX) * FormatInfo.BlockSizeX,
		FMath::DivideAndRoundUp<uint32>(MipHeight, FormatInfo.BlockSizeY) * FormatInfo.BlockSizeY);
}
