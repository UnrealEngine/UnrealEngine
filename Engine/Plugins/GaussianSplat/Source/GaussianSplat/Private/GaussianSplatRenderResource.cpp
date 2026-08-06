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

FGaussianSplatRenderResource::FGaussianSplatRenderResource(const FBox3f& InBounds, int32 InNumSplats, int32 InSHDegree, EGaussianSplatCoordinateSpace InSHCoordinateSpace, const FSharedStruct& InResourceData, FName InAssetName)
	: Bounds(InBounds)
	, NumSplats(InNumSplats)
	, SHDegree(InSHDegree)
	, SHCoordinateSpace(InSHCoordinateSpace)
	, ResourceData(InResourceData)
	, AssetName(InAssetName)
{
	SetOwnerName(InAssetName);
}

FString FGaussianSplatRenderResource::GetFriendlyName() const
{
	if (AssetName.IsNone())
	{
		return TEXT("FGaussianSplatRenderResource");
	}
	return FString::Printf(TEXT("FGaussianSplatRenderResource %s"), *AssetName.ToString());
}

uint64 FGaussianSplatRenderResource::GetGpuDataStrideForFloatBuffer(int32 SHDimension)
{
	return uint64(FGaussianSplatShared::EFloat_Stride) + uint64(SHDimension - 1) * sizeof(FVector3f);
}

uint64 FGaussianSplatRenderResource::GetGpuDataStrideForQuantizedBuffer(int32 SHDimension)
{
	return uint64(FGaussianSplatShared::EQuantized_Stride) + uint64(SHDimension - 1) * sizeof(uint32);
}

uint64 FGaussianSplatRenderResource::GetByteAddressBufferMaxInBytes()
{
	return FMath::Min<uint64>(GRHIGlobals.MaxViewSizeBytesForNonTypedBuffer, MAX_uint32);
}

FString FGaussianSplatRenderResource::CreateAllocationFailureString(uint64 RequiredBytes, uint64 MaxBytes) const
{
	return FString::Printf(
		TEXT("Allocation failure. Asset %s (splats=%s at SH=%d) requires %s (%s maximum allowed)."),
		*AssetName.ToString(), *FText::AsNumber(NumSplats).ToString(), SHDegree,
		*FText::AsMemory(RequiredBytes, EMemoryUnit::Unit_MiB).ToString(),
		*FText::AsMemory(MaxBytes, EMemoryUnit::Unit_MiB).ToString());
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
			if (BufferSize > ByteAddressBufferMaxInBytes)
			{
				UE_LOGF(LogTemp, Error, "%ls", *CreateAllocationFailureString(BufferSize, ByteAddressBufferMaxInBytes));
				ensureMsgf(false, TEXT("GaussianSplat asset %s exceeds the byte address buffer maximum, see the preceding log line for sizes"), *AssetName.ToString());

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

		GpuDataStride = uint32(GetGpuDataStrideForQuantizedBuffer(SHDimension));

		const uint64 BufferSize = uint64(QuantizedFormat->Data.Num()) * QuantizedFormat->Data.GetTypeSize();

		const uint64 ByteAddressBufferMaxInBytes = GetByteAddressBufferMaxInBytes();
		if (BufferSize > ByteAddressBufferMaxInBytes)
		{
			UE_LOGF(LogTemp, Error, "%ls", *CreateAllocationFailureString(BufferSize, ByteAddressBufferMaxInBytes));
			ensureMsgf(false, TEXT("GaussianSplat asset %s exceeds the byte address buffer maximum, see the preceding log line for sizes"), *AssetName.ToString());

			InitNullRHI(RHICmdList);
			return;
		}

		GpuBuffer = AllocatePooledBuffer(FRDGBufferDesc::CreateByteAddressDesc(BufferSize), TEXT("GaussianSplatRenderResource_Quantized"));

		void* UploadMemory = RHICmdList.LockBuffer(GpuBuffer->GetRHI(), 0, BufferSize, RLM_WriteOnly);
		FMemory::Memcpy(UploadMemory, QuantizedFormat->Data.GetData(), BufferSize);
		RHICmdList.UnlockBuffer(GpuBuffer->GetRHI());
	}
	else
	{
		InitNullRHI(RHICmdList);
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
		GEmptyResource = MakeShareable(new FGaussianSplatRenderResource(FBox3f(EForceInit::ForceInitToZero), 0, 0, EGaussianSplatCoordinateSpace::LH_FRU, FSharedStruct(), NAME_None));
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
