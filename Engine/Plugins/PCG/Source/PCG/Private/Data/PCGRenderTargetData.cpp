// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Data/PCGRenderTargetData.h"

#include "PCGContext.h"
#include "PCGModule.h"
#include "Engine/TextureRenderTarget.h"
#include "Engine/TextureRenderTarget2D.h"
#include "Engine/TextureRenderTarget2DArray.h"
#include "TextureResource.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(PCGRenderTargetData)

PCG_DEFINE_TYPE_INFO(FPCGDataTypeInfoRenderTarget2D, UPCGRenderTargetData)

namespace PCGRenderTargetDataHelpers
{
	// Multi-channel float formats: readable directly as FLinearColor (glReadPixels GL_FLOAT, valid for float surfaces).
	static bool SupportsDirectFloatReadback(ETextureRenderTargetFormat InFormat)
	{
		return InFormat == RTF_RGBA16f || InFormat == RTF_RGBA32f;
	}

	// Multi-channel fixed-point (UNORM) formats: must be read as FColor (glReadPixels GL_UNSIGNED_BYTE); GL_FLOAT is rejected on OpenGL ES.
	static bool SupportsDirectByteReadback(ETextureRenderTargetFormat InFormat)
	{
		return InFormat == RTF_RGBA8 || InFormat == RTF_RGB10A2;
	}
}

void UPCGRenderTargetData::Initialize(UTextureRenderTarget* InRenderTarget, uint32 InTextureIndex, const FTransform& InTransform, bool bInTakeOwnershipOfRenderTarget)
{
	InitializeInternal(InRenderTarget, InTextureIndex, InTransform, /*bInReadbackToCPU=*/false, bInTakeOwnershipOfRenderTarget);
}

void UPCGRenderTargetData::K2_InitializeWithIndex(UTextureRenderTarget* InRenderTarget, int32 InTextureIndex, const FTransform& InTransform, bool bInReadbackToCPU, bool bInTakeOwnershipOfRenderTarget)
{
	InitializeInternal(InRenderTarget, static_cast<uint32>(InTextureIndex), InTransform, bInReadbackToCPU, bInTakeOwnershipOfRenderTarget);
}

void UPCGRenderTargetData::InitializeInternal(UTextureRenderTarget* InRenderTarget, uint32 InTextureIndex, const FTransform& InTransform, bool bInReadbackToCPU, bool bInTakeOwnershipOfRenderTarget)
{
	if (InRenderTarget)
	{
		const bool bIsRenderTarget2D = InRenderTarget->IsA<UTextureRenderTarget2D>();
		if (!bIsRenderTarget2D && !InRenderTarget->IsA<UTextureRenderTarget2DArray>())
		{
			UE_LOGF(LogPCG, Error, "Render target data only supports 2D render targets and 2D render target arrays.");
			InRenderTarget = nullptr;
		}
		else if (InTextureIndex >= (bIsRenderTarget2D ? 1u : InRenderTarget->GetSurfaceArraySize()))
		{
			UE_LOGF(LogPCG, Error, "Texture index %u is out of bounds for render target '%ls'.", InTextureIndex, *InRenderTarget->GetName());
			InRenderTarget = nullptr;
		}
	}

	RenderTarget = InRenderTarget;
	TextureIndex = RenderTarget ? static_cast<int32>(InTextureIndex) : 0;
	bOwnsRenderTarget = RenderTarget && bInTakeOwnershipOfRenderTarget;
	Transform = InTransform;

	ColorData.Reset();
	Width = Height = 0;
	Format = PF_Unknown;
	NumMips = 0;

	if (RenderTarget)
	{
		Width = static_cast<int32>(RenderTarget->GetSurfaceWidth());
		Height = static_cast<int32>(RenderTarget->GetSurfaceHeight());
		Format = RenderTarget->GetFormat();

		const FTextureRHIRef InitRHI = GetRHI();
		NumMips = InitRHI ? InitRHI->GetDesc().NumMips : 0;

		// Never take resource ownership on assets.
		if (RenderTarget->IsAsset())
		{
			bOwnsRenderTarget = false;
		}
	}

	Bounds = FBox(EForceInit::ForceInit);
	Bounds += FVector(-1.0f, -1.0f, 0.0f);
	Bounds += FVector(1.0f, 1.0f, 0.0f);
	Bounds = Bounds.TransformBy(Transform);

	if (bInReadbackToCPU)
	{
		RequestCPUReadback();
	}
}

PRAGMA_DISABLE_DEPRECATION_WARNINGS
void UPCGRenderTargetData::Initialize(UTextureRenderTarget2D* InRenderTarget, const FTransform& InTransform, bool bInTakeOwnershipOfRenderTarget)
{
	Initialize(InRenderTarget, /*InTextureIndex=*/0, InTransform, bInTakeOwnershipOfRenderTarget);
}

void UPCGRenderTargetData::K2_Initialize(UTextureRenderTarget2D* InRenderTarget, const FTransform& InTransform, bool bInReadbackToCPU, bool bInTakeOwnershipOfRenderTarget)
{
	InitializeInternal(InRenderTarget, /*InTextureIndex=*/0, InTransform, bInReadbackToCPU, bInTakeOwnershipOfRenderTarget);
}

void UPCGRenderTargetData::InitializeInternal(UTextureRenderTarget2D* InRenderTarget, const FTransform& InTransform, bool bInReadbackToCPU, bool bInTakeOwnershipOfRenderTarget)
{
	InitializeInternal(InRenderTarget, /*InTextureIndex=*/0, InTransform, bInReadbackToCPU, bInTakeOwnershipOfRenderTarget);
}

void UPCGRenderTargetData::Initialize(UTextureRenderTarget2D* InRenderTarget, const FTransform& InTransform, bool bInSkipReadbackToCPU, bool bInTakeOwnershipOfRenderTarget)
{
	InitializeInternal(InRenderTarget, /*InTextureIndex=*/0, InTransform, /*bInReadbackToCPU=*/!bInSkipReadbackToCPU, bInTakeOwnershipOfRenderTarget);
}
PRAGMA_ENABLE_DEPRECATION_WARNINGS

bool UPCGRenderTargetData::RequestCPUReadback()
{
	check(IsInGameThread());

	if (IsReadbackComplete())
	{
		return true;
	}

	if (!RenderTarget)
	{
		bIsReadbackComplete = true;
		return true;
	}

	if (RenderTarget->IsA<UTextureRenderTarget2DArray>())
	{
		// Direct surface readback does not honor array slices on every RHI. Select the slice in the shader before reading a 2D staging texture.
		return DispatchReadbackFromGPU();
	}

	UTextureRenderTarget2D* RenderTarget2D = CastChecked<UTextureRenderTarget2D>(RenderTarget);
	const ETextureRenderTargetFormat RTFormat = RenderTarget2D->RenderTargetFormat;
	const bool bFloatReadback = PCGRenderTargetDataHelpers::SupportsDirectFloatReadback(RTFormat);

	if (!bFloatReadback && !PCGRenderTargetDataHelpers::SupportsDirectByteReadback(RTFormat))
	{
		// Anything else (e.g. single-channel PF_G8, which asserts in the RHI) goes through the shared compute-sample readback,
		// which samples into a readable RGBA/float staging texture and works for any samplable format.
		return DispatchReadbackFromGPU();
	}

	if (FTextureRenderTargetResource* RTResource = RenderTarget->GameThread_GetRenderTargetResource())
	{
		TRACE_CPUPROFILER_EVENT_SCOPE(UPCGRenderTargetData::RequestCPUReadback);
		const FIntRect Rect = FIntRect(0, 0, RenderTarget2D->SizeX, RenderTarget2D->SizeY);
		const FReadSurfaceDataFlags ReadPixelFlags(RCM_MinMax);

		if (bFloatReadback)
		{
			RTResource->ReadLinearColorPixels(ColorData, ReadPixelFlags, Rect);
		}
		else
		{
			// UNORM formats must be read as 8-bit; glReadPixels(GL_FLOAT) is rejected for fixed-point targets on OpenGL ES.
			TArray<FColor> ByteData;
			RTResource->ReadPixels(ByteData, ReadPixelFlags, Rect);

			ColorData.SetNumUninitialized(ByteData.Num());
			for (int32 PixelIndex = 0; PixelIndex < ByteData.Num(); ++PixelIndex)
			{
				ColorData[PixelIndex] = ByteData[PixelIndex].ReinterpretAsLinear();
			}
		}
	}

	bIsReadbackComplete = true;
	return true;
}

void UPCGRenderTargetData::ReleaseTransientResources(const TCHAR* InReason)
{
	if (bOwnsRenderTarget && RenderTarget)
	{
		RenderTarget->ReleaseResource();
		RenderTarget = nullptr;
		bOwnsRenderTarget = false;
	}
}

void UPCGRenderTargetData::AddToCrc(FArchiveCrc32& Ar, bool bFullDataCrc) const
{
	Super::AddToCrc(Ar, bFullDataCrc);

	// This data does not have a bespoke CRC implementation so just use a global unique data CRC.
	AddUIDToCrc(Ar);
}

UTexture* UPCGRenderTargetData::GetTexture() const
{
	return RenderTarget;
}

FTextureRHIRef UPCGRenderTargetData::GetRHI() const
{
	// TODO: This makes no attempt to actually acquire the resource after it has been written or, nor does it ensure
	// resource transitions/barriers. Only works if RT is already populated and does not work if RT is rendered every frame.
	FTextureResource* Resource = RenderTarget ? RenderTarget->GetResource() : nullptr;
	return Resource ? Resource->GetTextureRHI() : nullptr;
}

UPCGSpatialData* UPCGRenderTargetData::CopyInternal(FPCGContext* Context) const
{
	UPCGRenderTargetData* NewRenderTargetData = FPCGContext::NewObject_AnyThread<UPCGRenderTargetData>(Context);

	CopyBaseTextureData(NewRenderTargetData);

	// TODO: We can't really support copying owned things at this point, so we will relinquish assumed ownership.
	if (!ensure(!bOwnsRenderTarget))
	{
		const_cast<UPCGRenderTargetData*>(this)->bOwnsRenderTarget = false;
	}

	NewRenderTargetData->RenderTarget = RenderTarget;
	NewRenderTargetData->TextureIndex = TextureIndex;
	NewRenderTargetData->bOwnsRenderTarget = false;

	return NewRenderTargetData;
}
