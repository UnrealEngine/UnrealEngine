// Copyright Epic Games, Inc. All Rights Reserved.

#include "Inputs/WaterInputDirectionSettings.h"

#include "RenderingThread.h"
#include "RenderResource.h"
#include "DynamicData/WaterInputWavesProxy.h"
#include "Engine/Texture.h"
#include "Math/UnrealMathUtility.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(WaterInputDirectionSettings)

bool FWaterInputDirectionSettings::IsReady() const
{
	return DirectionMode != EWaterWaveDirectionMode::DirectionTexture ||
		!DirectionTexture ||
		(!DirectionTexture->IsCompiling()
#if WITH_EDITOR
		&& DirectionTexture->IsAsyncCacheComplete()
#endif
		);
}

void FWaterInputDirectionSettings::FillProxy(FWaterInputWavesProxy& InOutProxy) const
{
	check(IsInGameThread());
	InOutProxy.DirectionMode = DirectionMode;

	if (DirectionMode == EWaterWaveDirectionMode::Directional)
	{
		const float AngleRadians = FMath::DegreesToRadians(DirectionHeadingAngle);
		InOutProxy.Direction = FVector2f(FMath::Cos(AngleRadians), FMath::Sin(AngleRadians));
	}
	else if (DirectionMode == EWaterWaveDirectionMode::DirectionTexture)
	{
		if (UTexture* DirectionSource = DirectionTexture.Get())
		{
			InOutProxy.DirectionTexture = MakeShared<FTextureReferenceRHIRef, ESPMode::ThreadSafe>();
			// Runs after reference initialization and before proxy publication. Texture destruction fences this command.
			ENQUEUE_RENDER_COMMAND(CaptureWaterDirectionTexture)(
				[Reference = &DirectionSource->TextureReference, Target = InOutProxy.DirectionTexture](FRHICommandListImmediate&)
				{
					*Target = Reference->TextureReferenceRHI;
				});
		}
	}
	else if (DirectionMode == EWaterWaveDirectionMode::Radial || DirectionMode == EWaterWaveDirectionMode::Spline || DirectionMode == EWaterWaveDirectionMode::FlowAligned)
	{
		InOutProxy.SetFlipDirection(bFlipDirection);
	}
}
