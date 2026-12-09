// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Tests/PCGTestsCommon.h"

#include "Data/PCGRenderTargetData.h"
#include "Data/PCGTextureData.h"

#include "Engine/Texture2D.h"
#include "Engine/TextureRenderTarget2DArray.h"
#include "Misc/AutomationTest.h"
#include "PooledRenderTarget.h"
#include "RenderGraphBuilder.h"
#include "RenderGraphUtils.h"
#include "RenderingThread.h"
#include "TextureResource.h"
#include "UObject/StrongObjectPtr.h"

#if WITH_EDITORONLY_DATA
#include "RenderCooker/TextureBuildData.h"
#endif

#if WITH_EDITOR

IMPLEMENT_CUSTOM_SIMPLE_AUTOMATION_TEST(FPCGTextureDataOffsetTilingRotation, FPCGTestBaseClass, "Plugins.PCG.Texture.OffsetTilingRotation", PCGTestsCommon::TestFlags)

bool FPCGTextureDataOffsetTilingRotation::RunTest(const FString& Parameters)
{
	const int32 TextureSize = 128;
	const int32 WhitePixelX = 50;
	const int32 WhitePixelY = 70;

	TArray<FColor> Pixels;
	Pixels.Init(FColor::Black, TextureSize * TextureSize);
	Pixels[WhitePixelY * TextureSize + WhitePixelX] = FColor::White;

	UTexture2D* Texture2D = UTexture2D::CreateTransient(TextureSize, TextureSize, EPixelFormat::PF_B8G8R8A8);
	Texture2D->CompressionSettings = TextureCompressionSettings::TC_VectorDisplacementmap;
	Texture2D->SRGB = 0;
	Texture2D->GetPartial<FTextureBuildData>().MipGenSettings = TMGS_NoMipmaps;
	Texture2D->UpdateResource();

	void* RawTextureData = Texture2D->GetPlatformData()->Mips[0].BulkData.Lock(LOCK_READ_WRITE);

	FMemory::Memcpy(RawTextureData, Pixels.GetData(), Pixels.Num() * sizeof(FColor));

	Texture2D->GetPlatformData()->Mips[0].BulkData.Unlock();
	Texture2D->UpdateResource();

	UPCGTextureData* TextureData = NewObject<UPCGTextureData>();
	TextureData->bUseAdvancedTiling = true;

	bool bTestPassed = true;

	FTransform Transform;
	while (!TextureData->Initialize(Texture2D, /*TextureIndex=*/0, Transform)) {}

	// CPU readback is deferred; poll until ColorData is populated before sampling.
	while (!TextureData->RequestCPUReadback()) {}

	bTestPassed &= TestTrue("Texture data successfully initialized", TextureData->IsSuccessfullyInitialized());

	if (TextureData->IsSuccessfullyInitialized())
	{
		FRandomStream RandomStream;
		FPCGPoint OutPoint;

		const float PixelCenterX = WhitePixelX + 0.5f;
		const float PixelCenterY = WhitePixelY + 0.5f;

		const float TextureSpacePixelX = PixelCenterX / TextureSize;
		const float ScaledPixelX = (2.0f * TextureSpacePixelX) - 1.0f;
		const float TextureSpacePixelY = PixelCenterY / TextureSize;
		const float ScaledPixelY = (2.0f * TextureSpacePixelY) - 1.0f;

		{
			TextureData->Rotation = 0.f;

			// sampling with no offset
			TextureData->CenterOffset = FVector2D::ZeroVector;
			TextureData->SamplePoint(FTransform(), FBox(), OutPoint, nullptr);
			bTestPassed &= TestEqual("Valid color sampled for no offset at (0, 0)", OutPoint.Color, static_cast<FVector>(FColor::Black));

			// sampling at position, with no offset
			TextureData->CenterOffset = FVector2D::ZeroVector;
			TextureData->SamplePoint(FTransform(FVector(0.5, 0.5, 0.0)), FBox(), OutPoint, nullptr);
			bTestPassed &= TestEqual("Valid color sampled for no offset at position", OutPoint.Color, static_cast<FVector>(FColor::Black));

			// sampling at expected position
			TextureData->CenterOffset = FVector2D::ZeroVector;
			TextureData->SamplePoint(FTransform(FVector(ScaledPixelX, ScaledPixelY, 0)), FBox(), OutPoint, nullptr);
			bTestPassed &= TestEqual("Valid color sampled at expected position", OutPoint.Color, static_cast<FVector>(FColor::White));

			// sampling with offset
			TextureData->CenterOffset = FVector2D(0.5 - TextureSpacePixelX, 0.5 - TextureSpacePixelY);
			TextureData->SamplePoint(FTransform(), FBox(), OutPoint, nullptr);
			bTestPassed &= TestEqual("Valid color sampled for offset from (0, 0)", OutPoint.Color, static_cast<FVector>(FColor::White));

			// sampling at position, with offset
			TextureData->CenterOffset = FVector2D(1.0 - TextureSpacePixelX, 1.0 - TextureSpacePixelY);
			TextureData->SamplePoint(FTransform(FVector(1.0, 1.0, 0.0)), FBox(), OutPoint, nullptr);
			bTestPassed &= TestEqual("Valid color sampled for offset from position", OutPoint.Color, static_cast<FVector>(FColor::White));

			for (float Rotation = -360.f; Rotation < 360.f; Rotation += 10.f)
			{
				const float Theta = FMath::DegreesToRadians(Rotation);
				const float CosTheta = FMath::Cos(Theta);
				const float SinTheta = FMath::Sin(Theta);
				const FVector::FReal X = (ScaledPixelX * CosTheta) - (ScaledPixelY * SinTheta);
				const FVector::FReal Y = (ScaledPixelY * CosTheta) + (ScaledPixelX * SinTheta);

				FTransform RotatedTransform(FVector(X, Y, 0.f));

				// sampling with rotation at black position
				TextureData->Rotation = -Rotation;
				TextureData->CenterOffset = FVector2D::ZeroVector;
				TextureData->SamplePoint(FTransform(FVector(0.5, 0.5, 0.0)), FBox(), OutPoint, nullptr);
				bTestPassed &= TestEqual("Valid color sampled for rotated off-position", OutPoint.Color, static_cast<FVector>(FColor::Black));

				// sampling with rotation at white position
				TextureData->Rotation = -Rotation;
				TextureData->CenterOffset = FVector2D::ZeroVector;
				TextureData->SamplePoint(RotatedTransform, FBox(), OutPoint, nullptr);
				bTestPassed &= TestEqual("Valid color sampled for rotated position", OutPoint.Color, static_cast<FVector>(FColor::White));
			}
		}
	}

	return bTestPassed;
}

IMPLEMENT_CUSTOM_SIMPLE_AUTOMATION_TEST(FPCGRenderTargetArraySliceReadback, FPCGTestBaseClass, "Plugins.PCG.Texture.RenderTargetArraySliceReadback", PCGTestsCommon::TestFlags | EAutomationTestFlags::NonNullRHI)

bool FPCGRenderTargetArraySliceReadback::RunTest(const FString& Parameters)
{
	const int32 TextureSize = 4;

	// Distinct, exactly-representable colors so each slice is unambiguously identifiable after readback.
	const TArray<FLinearColor> SliceColors =
	{
		FLinearColor(1.0f, 0.0f, 0.0f, 1.0f),
		FLinearColor(0.0f, 1.0f, 0.0f, 1.0f),
		FLinearColor(0.0f, 0.0f, 1.0f, 1.0f)
	};
	const int32 NumSlices = SliceColors.Num();

	UTextureRenderTarget2DArray* RenderTargetArray = NewObject<UTextureRenderTarget2DArray>();
	// Per-slice render target views are required to clear individual non-zero slices to distinct colors.
	RenderTargetArray->bTargetArraySlicesIndependently = true;
	// Float format avoids 8-bit/gamma quantization.
	RenderTargetArray->Init(TextureSize, TextureSize, NumSlices, EPixelFormat::PF_FloatRGBA);
	RenderTargetArray->UpdateResourceImmediate(/*bClearRenderTarget=*/true);

	// Fill each slice with its own color on the render thread.
	ENQUEUE_RENDER_COMMAND(FPCGFillRenderTargetArraySlices)(
		[RenderTargetArray, SliceColors](FRHICommandListImmediate& RHICmdList)
		{
			FTextureRenderTargetResource* Resource = RenderTargetArray->GetRenderTargetResource();
			FRHITexture* TextureRHI = Resource ? Resource->GetTextureRHI().GetReference() : nullptr;
			if (!TextureRHI)
			{
				return;
			}

			FRDGBuilder GraphBuilder(RHICmdList);
			FRDGTextureRef TextureRDG = GraphBuilder.RegisterExternalTexture(CreateRenderTarget(TextureRHI, TEXT("PCGTest_RenderTargetArray")));

			for (int32 Slice = 0; Slice < SliceColors.Num(); ++Slice)
			{
				FRDGTextureClearInfo ClearInfo;
				ClearInfo.ClearColor = SliceColors[Slice];
				ClearInfo.FirstSliceIndex = static_cast<uint32>(Slice);
				ClearInfo.NumSlices = 1;
				AddClearRenderTargetPass(GraphBuilder, TextureRDG, ClearInfo);
			}

			GraphBuilder.Execute();
		});

	FlushRenderingCommands();

	// Reading back each slice must return that slice's color, proving the slice index is honored end to end.
	for (int32 Slice = 0; Slice < NumSlices; ++Slice)
	{
		TStrongObjectPtr<UPCGRenderTargetData> RenderTargetData(NewObject<UPCGRenderTargetData>());

		const FTransform Transform;
		RenderTargetData->Initialize(RenderTargetArray, Slice, Transform);

		ADD_LATENT_AUTOMATION_COMMAND(FUntilCommand(
			[this, RenderTargetData, Slice, Expected = SliceColors[Slice], TextureSize]()
			{
				if (!RenderTargetData->RequestCPUReadback())
				{
					return false;
				}

				const TArray<FLinearColor>& ColorData = RenderTargetData->GetColorData();
				if (TestEqual(FString::Printf(TEXT("Slice %d read back one slice of texels"), Slice), ColorData.Num(), TextureSize * TextureSize))
				{
					for (int32 Texel = 0; Texel < ColorData.Num(); ++Texel)
					{
						const FLinearColor& Actual = ColorData[Texel];
						TestTrue(FString::Printf(TEXT("Slice %d texel %d color matches (expected %s, got %s)"), Slice, Texel, *Expected.ToString(), *Actual.ToString()), Actual.Equals(Expected, /*Tolerance=*/0.01f));
					}
				}

				return true;
			},
			[this, Slice]()
			{
				AddError(FString::Printf(TEXT("Slice %d readback timed out"), Slice));
				return true;
			},
			/*InTimeout=*/10.0f));
	}

	return true;
}
#endif
