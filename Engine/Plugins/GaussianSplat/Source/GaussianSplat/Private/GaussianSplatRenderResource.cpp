// Copyright Epic Games, Inc. All Rights Reserved.

#include "GaussianSplatRenderResource.h"

#include "GaussianSplatShared.h"
#include "GaussianSplatCommon.h"
#include "GaussianSplatFormats.h"

#include "RenderGraphUtils.h"
#include "RenderingThread.h"
#include "RHIGlobals.h"

#include "Internationalization/Text.h"

static UE::FMutex GEmptyResourceGuard;
static TSharedPtr<FGaussianSplatRenderResource> GEmptyResource;

namespace
{
	uint64 GetByteAddressBufferMaxInBytes()
	{
		return FMath::Min<uint64>(GRHIGlobals.MaxViewSizeBytesForNonTypedBuffer, MAX_uint32);
	}

	FString FormatSplatCount(int64 Count)
	{
		return FText::AsNumber(Count).ToString();
	}

	FString FormatBytesAsMegabytes(uint64 NumBytes)
	{
		const double Megabytes = double(NumBytes) / (1024.0 * 1024.0);

		FNumberFormattingOptions Options;
		Options.SetUseGrouping(true);
		Options.SetMinimumFractionalDigits(2);
		Options.SetMaximumFractionalDigits(2);
		return FText::AsNumber(Megabytes, &Options).ToString();
	}
}

FGaussianSplatRenderResource::FGaussianSplatRenderResource(const FBox3f& InBounds, int32 InNumSplats, int32 InSHDegree, EGaussianSplatCoordinateSpace InSHCoordinateSpace, const FSharedStruct& InResourceData)
	: Bounds(InBounds)
	, NumSplats(InNumSplats)
	, SHDegree(InSHDegree)
	, SHCoordinateSpace(InSHCoordinateSpace)
	, ResourceData(InResourceData)
{
}

uint64 FGaussianSplatRenderResource::GetGpuDataStrideForFloatBuffer(int32 SHDimension)
{
	return uint64(FGaussianSplatShared::EFloat_Stride) + uint64(SHDimension - 1) * sizeof(FVector3f);
}

void FGaussianSplatRenderResource::InitNullRHI(FRHICommandListBase& RHICmdList)
{
	NumSplats = 0;
	GpuDataStride = 0;

	const uint64 BufferSize = FGaussianSplatShared::EFloat_Stride;
	GpuBuffer = AllocatePooledBuffer(FRDGBufferDesc::CreateByteAddressDesc(BufferSize), TEXT("GaussianSplatRenderResource_Null"));
	uint8* UploadMemory = static_cast<uint8*>(RHICmdList.LockBuffer(GpuBuffer->GetRHI(), 0, BufferSize, RLM_WriteOnly));
	FMemory::Memset(UploadMemory, 0, BufferSize);
	RHICmdList.UnlockBuffer(GpuBuffer->GetRHI());
}

void FGaussianSplatRenderResource::InitRHI(FRHICommandListBase& RHICmdList)
{
	Super::InitRHI(RHICmdList);

	const int32 SHDimension = GaussianSplatCommon::GetSHDimension(SHDegree);
	if (const FGaussianSplatFormatFloat* FloatFormat = ResourceData.GetPtr<FGaussianSplatFormatFloat>())
	{
		// Special case handling for the empty resources
		if (NumSplats == 0)
		{
			check(FloatFormat->BaseData.Num() == 1);
			InitNullRHI(RHICmdList);
		}
		else
		{
			GpuDataStride = uint32(GetGpuDataStrideForFloatBuffer(SHDimension));

			const uint64 BufferSize = uint64(NumSplats) * uint64(GpuDataStride);

			const uint64 ByteAddressBufferMaxInBytes = GetByteAddressBufferMaxInBytes();
			if (!ensureMsgf(BufferSize <= ByteAddressBufferMaxInBytes,
				TEXT("Allocation failure. Splats=%s at SH=%d require %s MB (%s MB maximum allowed)"),
				*FormatSplatCount(NumSplats), SHDegree, *FormatBytesAsMegabytes(BufferSize), *FormatBytesAsMegabytes(ByteAddressBufferMaxInBytes)))
			{
				InitNullRHI(RHICmdList);
				return;
			}

			GpuBuffer = AllocatePooledBuffer(FRDGBufferDesc::CreateByteAddressDesc(BufferSize), TEXT("GaussianSplatRenderResource_Float"));

			uint8* UploadMemory = static_cast<uint8*>(RHICmdList.LockBuffer(GpuBuffer->GetRHI(), 0, BufferSize, RLM_WriteOnly));
			for (int32 iSplat = 0; iSplat < NumSplats; ++iSplat)
			{
				const FGaussianSplatFormatFloat::FBaseData& BaseData = FloatFormat->BaseData[iSplat];
				const FVector3f* SHData = &FloatFormat->SHData[iSplat * SHDimension];

				const uint64 WriteOffset = uint64(iSplat) * uint64(GpuDataStride);
				FMemory::Memcpy(&UploadMemory[WriteOffset + FGaussianSplatShared::EFloat_PositionOffset],			&BaseData.Position,	sizeof(FVector3f));
				FMemory::Memcpy(&UploadMemory[WriteOffset + FGaussianSplatShared::EFloat_ScaleOffset],				&BaseData.Scale,	sizeof(FVector3f));
				FMemory::Memcpy(&UploadMemory[WriteOffset + FGaussianSplatShared::EFloat_RotationOffset],			&BaseData.Rotation,	sizeof(FQuat4f));
				FMemory::Memcpy(&UploadMemory[WriteOffset + FGaussianSplatShared::EFloat_ColorOpacityOffset],		&SHData[0],			sizeof(FVector3f));
				FMemory::Memcpy(&UploadMemory[WriteOffset + FGaussianSplatShared::EFloat_ColorOpacityOffset + 12u],	&BaseData.Opacity,	sizeof(float));

				uint64 SHWriteOffset = WriteOffset + FGaussianSplatShared::EFloat_Stride;
				for (int32 iCoef = 1; iCoef < SHDimension; ++iCoef)
				{
					FMemory::Memcpy(&UploadMemory[SHWriteOffset], &SHData[iCoef], sizeof(FVector3f));
					SHWriteOffset += sizeof(FVector3f);
				}
			}
			RHICmdList.UnlockBuffer(GpuBuffer->GetRHI());
		}
	}
	else if (const FGaussianSplatFormatQuantized* QuantizedFormat = ResourceData.GetPtr<FGaussianSplatFormatQuantized>())
	{
		// Currently don't support an empty quantized format
		check(NumSplats > 0);

		GpuDataStride = FGaussianSplatShared::EQuantized_Stride + ((SHDimension - 1) * sizeof(uint32));

		const uint64 BufferSize = uint64(QuantizedFormat->Data.Num()) * QuantizedFormat->Data.GetTypeSize();

		const uint64 ByteAddressBufferMaxInBytes = GetByteAddressBufferMaxInBytes();
		if (!ensureMsgf(BufferSize <= ByteAddressBufferMaxInBytes,
			TEXT("Allocation failure. Splats=%s at SH=%d require %s MB (%s MB maximum allowed)"),
			*FormatSplatCount(NumSplats), SHDegree, *FormatBytesAsMegabytes(BufferSize), *FormatBytesAsMegabytes(ByteAddressBufferMaxInBytes)))
		{
			InitNullRHI(RHICmdList);
			return;
		}

		GpuBuffer = AllocatePooledBuffer(FRDGBufferDesc::CreateByteAddressDesc(BufferSize), TEXT("GaussianSplatRenderResource_Quantized"));

		void* UploadMemory = RHICmdList.LockBuffer(GpuBuffer->GetRHI(), 0, BufferSize, RLM_WriteOnly);
		FMemory::Memcpy(UploadMemory, QuantizedFormat->Data.GetData(), BufferSize);
		RHICmdList.UnlockBuffer(GpuBuffer->GetRHI());
	}
}

void FGaussianSplatRenderResource::ReleaseRHI()
{
	Super::ReleaseRHI();
	GpuBuffer = nullptr;
	ResourceData = FSharedStruct();
}

// Returns a pointer to an empty resource
// Can be used to bind valid data to the GPU in the case of needing dummy data
TSharedPtr<FGaussianSplatRenderResource> FGaussianSplatRenderResource::GetEmptyResource()
{
	check(IsInGameThread());

	UE::TScopeLock Lock(GEmptyResourceGuard);

	if (GEmptyResource.IsValid() == false)
	{
		GEmptyResource = MakeShareable(new FGaussianSplatRenderResource(FBox3f(EForceInit::ForceInitToZero), 0, 0, EGaussianSplatCoordinateSpace::LH_FRU, FSharedStruct()));
		BeginInitResource(GEmptyResource.Get());
	}
	return GEmptyResource;
}

void FGaussianSplatRenderResource::ReleaseEmptyResource()
{
	check(IsInGameThread());

	UE::TScopeLock Lock(GEmptyResourceGuard);

	if (GEmptyResource.IsValid())
	{
		BeginReleaseResource(GEmptyResource.Get());
		FlushRenderingCommands();
		GEmptyResource.Reset();
	}
}
