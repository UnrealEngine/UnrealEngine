// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Containers/ResourceArray.h"
#include "RHITextureInitializer.h"
#include "RHICore.h"
#include "RHICommandList.h"
#include "RHICoreInitializerCommon.h"
#include "RHICoreTexture.h"
#include "RHITextureUtils.h"
#include "RenderUtils.h"

namespace UE::RHICore
{
	struct FBaseTextureInitializerImplementation : public FRHITextureInitializer
	{
		FBaseTextureInitializerImplementation(FRHICommandListBase& RHICmdList, FRHITexture* InTexture, void* InWritableData, uint64 InWritableSize, FFinalizeCallback&& InFinalizeCallback, FGetSubresourceCallback&& InGetSubresourceCallback)
			: FRHITextureInitializer(RHICmdList, InTexture, InWritableData, InWritableSize, Forward<FFinalizeCallback>(InFinalizeCallback), Forward<FGetSubresourceCallback>(InGetSubresourceCallback))
		{
		}
		FBaseTextureInitializerImplementation(FRHICommandListBase& RHICmdList, FRHITexture* Texture, FFinalizeCallback&& InFinalizeCallback)
			: FRHITextureInitializer(RHICmdList, Texture, nullptr, 0, Forward<FFinalizeCallback>(InFinalizeCallback), nullptr)
		{
		}

		void* GetWritableData() const
		{
			return WritableData;
		}

		uint64 GetWritableSize() const
		{
			return WritableSize;
		}
	};

	// Texture initializer that just returns the texture on finalize.
	struct FDefaultTextureInitializer : public FBaseTextureInitializerImplementation
	{
		FDefaultTextureInitializer(FRHICommandListBase& RHICmdList, FRHITexture* Texture)
			: FBaseTextureInitializerImplementation(RHICmdList, Texture,
				[Texture = TRefCountPtr<FRHITexture>(Texture)](FRHICommandListBase&) mutable
				{
					return MoveTemp(Texture);
				}
			)
		{
		}
	};

	struct FDefaultLayoutTextureInitializer : public FBaseTextureInitializerImplementation
	{
		FDefaultLayoutTextureInitializer(FRHICommandListBase& RHICmdList, FRHITexture* InTexture, void* InMemory, uint64 InMemorySize, FFinalizeCallback&& FinalizeFunc)
			: FBaseTextureInitializerImplementation(RHICmdList, InTexture, InMemory, InMemorySize, Forward<FFinalizeCallback>(FinalizeFunc),
				[Texture = TRefCountPtr<FRHITexture>(InTexture), WritableData = InMemory](FRHITextureInitializer::FSubresourceIndex SubresourceIndex)
				{
					const FRHITextureDesc& TextureDesc = Texture->GetDesc();

					uint64 SubresourceStride = 0;
					uint64 SubresourceSize = 0;
					const uint64 Offset = UE::RHITextureUtils::CalculateSubresourceOffset(TextureDesc, SubresourceIndex.FaceIndex, SubresourceIndex.ArrayIndex, SubresourceIndex.MipIndex, SubresourceStride, SubresourceSize);

					FRHITextureSubresourceInitializer Result{};
					Result.Data = reinterpret_cast<uint8*>(WritableData) + Offset;
					Result.Stride = SubresourceStride;
					Result.Size = SubresourceSize;

					return Result;
				}
			)
		{
		}
	};

	// Texture Initializer that uses Lock/Unlock to upload initial data
	struct FLockTextureInitializer : public FDefaultLayoutTextureInitializer
	{
		FLockTextureInitializer(FRHICommandListBase& RHICmdList, FRHITexture* InTexture, void* InMemory, uint64 InMemorySize)
			: FDefaultLayoutTextureInitializer(RHICmdList, InTexture, InMemory, InMemorySize,
				[Texture = TRefCountPtr<FRHITexture>(InTexture), WritableMemory = FInitializerScopedMemory(InMemory)](FRHICommandListBase& InRHICmdList) mutable
				{
					FRHICommandListImmediate& RHICmdList = InRHICmdList.GetAsImmediate();

					const FRHITextureDesc& TextureDesc = Texture->GetDesc();
					const uint32 FaceCount = TextureDesc.IsTextureCube() ? 6 : 1;

					for (uint32 FaceIndex = 0; FaceIndex < FaceCount; FaceIndex++)
					{
						for (uint32 ArrayIndex = 0; ArrayIndex < TextureDesc.ArraySize; ArrayIndex++)
						{
							for (uint32 MipIndex = 0; MipIndex < TextureDesc.NumMips; MipIndex++)
							{
								uint64 SubresourceStride = 0;
								uint64 SubresourceSize = 0;
								const uint64 Offset = UE::RHITextureUtils::CalculateSubresourceOffset(TextureDesc, FaceIndex, ArrayIndex, MipIndex, SubresourceStride, SubresourceSize);

								const FRHILockTextureArgs LockArgs = FRHILockTextureArgs::LockCubeFace(Texture, FaceIndex, ArrayIndex, MipIndex, RLM_WriteOnly, false);

								FRHILockTextureResult LockResult = RHICmdList.LockTexture(LockArgs);
								check(LockResult.ByteCount <= SubresourceSize);
								check(LockResult.Stride == SubresourceStride);

								FMemory::Memcpy(LockResult.Data, reinterpret_cast<uint8*>(WritableMemory.Pointer) + Offset, SubresourceSize);

								RHICmdList.UnlockTexture(LockArgs);
							}
						}
					}

					return MoveTemp(Texture);
				})
		{
		}
	};

	static FLockTextureInitializer CreateLockTextureInitializer(FRHICommandListBase& RHICmdList, FRHITexture* Texture, const FRHITextureCreateDesc& CreateDesc)
	{
		const uint64 WritableMemorySize = UE::RHITextureUtils::CalculateTextureSize(CreateDesc);
		void* WritableMemory = FMemory::Malloc(WritableMemorySize, 16);

		return FLockTextureInitializer(RHICmdList, Texture, WritableMemory, WritableMemorySize);
	}

	// Calls Callback(SubresourceIndex, CombinedArrayIndex) for every subresource of Desc from FirstMipIndex onwards.
	// A partially resident texture only has memory committed from its first resident mip onwards.
	template <typename CallbackType>
	void EnumerateSubresources(const FRHITextureDesc& Desc, int32 FirstMipIndex, CallbackType&& Callback)
	{
		const int32 FaceCount = Desc.IsTextureCube() ? 6 : 1;

		for (int32 ArrayIndex = 0; ArrayIndex < Desc.ArraySize; ++ArrayIndex)
		{
			for (int32 FaceIndex = 0; FaceIndex < FaceCount; ++FaceIndex)
			{
				for (int32 MipIndex = FirstMipIndex; MipIndex < Desc.NumMips; ++MipIndex)
				{
					// Field order is (Face, Array, Mip), so always set by name rather than positional brace-init.
					FRHITextureSubresourceIndex SubresourceIndex;
					SubresourceIndex.MipIndex   = MipIndex;
					SubresourceIndex.ArrayIndex = ArrayIndex;
					SubresourceIndex.FaceIndex  = FaceIndex;

					Callback(SubresourceIndex, GetCombinedArrayIndex(Desc, FaceIndex, ArrayIndex));
				}
			}
		}
	}

	// Copies a provider's subresource into Dest: flat memcpy when the pitches match, row-by-row repitch otherwise.
	// DestRows is height in TEXELS, not block rows; the repitch divides by BlockSizeY itself.
	// DestDepth is the slice count, since a volume mip is one subresource holding every slice.
	inline void CopyDataProviderSubresource(const FRHITextureDataProvider::FSubresourceData& Source, void* Dest, uint64 DestSize, uint32 DestStride, uint32 DestRows, uint32 DestDepth, EPixelFormat Format)
	{
		if (Source.RowPitch == 0 || DestStride == 0 || DestStride == Source.RowPitch)
		{
			FMemory::Memcpy(Dest, Source.Data, FMath::Min<uint64>(Source.Size, DestSize));
			return;
		}

		// CopyTextureData2D consults neither buffer's size, so bound the row count by what fits in both.
		const uint32 BlockSizeY = GPixelFormats[Format].BlockSizeY;
		const uint64 BlockRows = FMath::DivideAndRoundUp<uint64>(DestRows, BlockSizeY);

		const uint64 SrcSlicePitch  = (uint64)Source.RowPitch * BlockRows;
		const uint64 DestSlicePitch = (uint64)DestStride * BlockRows;

		for (uint32 Slice = 0; Slice < FMath::Max(DestDepth, 1u); ++Slice)
		{
			const uint64 SrcOffset  = Slice * SrcSlicePitch;
			const uint64 DestOffset = Slice * DestSlicePitch;
			if (SrcOffset >= Source.Size || DestOffset >= DestSize)
			{
				break;
			}

			const uint64 SafeBlockRows = FMath::Min(BlockRows,
				FMath::Min((Source.Size - SrcOffset) / Source.RowPitch, (DestSize - DestOffset) / DestStride));
			if (SafeBlockRows == 0)
			{
				break;
			}

			CopyTextureData2D(
				reinterpret_cast<const uint8*>(Source.Data) + SrcOffset,
				reinterpret_cast<uint8*>(Dest) + DestOffset,
				(uint32)(SafeBlockRows * BlockSizeY), Format, Source.RowPitch, DestStride);
		}
	}

	// Fills a writable-layout initializer by pulling each subresource from the provider.
	// Destinations come from the initializer's own GetSubresource(), so this is agnostic to each RHI's buffer layout.
	static void FillTextureInitializerFromDataProvider(FRHITextureInitializer& Initializer, const FRHITextureDesc& Desc, const FRHITextureDataProvider& Provider, int32 FirstMipIndex = 0)
	{
		EnumerateSubresources(Desc, FirstMipIndex,
			[&Initializer, &Desc, &Provider](FRHITextureSubresourceIndex ProviderIndex, uint32 /*CombinedArrayIndex*/)
			{
				FRHITextureInitializer::FSubresourceIndex SubresourceIndex;
				SubresourceIndex.MipIndex   = ProviderIndex.MipIndex;
				SubresourceIndex.ArrayIndex = ProviderIndex.ArrayIndex;
				SubresourceIndex.FaceIndex  = ProviderIndex.FaceIndex;

				const FRHITextureSubresourceInitializer Dest = Initializer.GetSubresource(SubresourceIndex);

				if (const FRHITextureDataProvider::FSubresourceData Source = Provider.Requester(ProviderIndex); Source.Data)
				{
					const FUintVector3 MipExtents = UE::RHITextureUtils::CalculateMipExtents(Desc, ProviderIndex.MipIndex);
					CopyDataProviderSubresource(Source, Dest.Data, Dest.Size, static_cast<uint32>(Dest.Stride), MipExtents.Y, MipExtents.Z, Desc.Format);
				}
				else
				{
					// The whole buffer is handed to the RHI, so a subresource with no data still has to be initialized.
					FMemory::Memzero(Dest.Data, Dest.Size);
				}

				if (Provider.Discarder)
				{
					Provider.Discarder(ProviderIndex);
				}
			});
	}

	static FRHITextureInitializer HandleUnknownTextureInitializerInitAction(FRHICommandListBase& RHICmdList, const FRHITextureCreateDesc& CreateDesc)
	{
		UE_LOGF(LogRHICore, Fatal, "Unknown or unhandled ERHITextureInitAction: %d", static_cast<uint32>(CreateDesc.InitAction));

		FRHITexture* Texture = nullptr;
		return UE::RHICore::FDefaultTextureInitializer(RHICmdList, Texture);
	}
}
