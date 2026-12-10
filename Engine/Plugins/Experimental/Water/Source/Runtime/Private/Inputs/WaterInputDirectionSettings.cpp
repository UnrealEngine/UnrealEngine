// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Inputs/WaterInputDirectionSettings.h"

#include "RenderingThread.h"
#include "RenderResource.h"
#include "DynamicData/WaterInputWavesProxy.h"
#include "Engine/Texture.h"
#include "Math/UnrealMathUtility.h"

#if WITH_EDITOR
#include "WaterWaves.h"
#include "UObject/Class.h"
#endif

#include UE_INLINE_GENERATED_CPP_BY_NAME(WaterInputDirectionSettings)

#if WITH_EDITOR
TArray<FString> FWaterInputDirectionSettings::GetRestrictedModes(const UWaterWavesBase* Waves)
{
	TArray<FString> RestrictedModes;
	if (const UWaterWaves* Source = Waves ? Waves->GetWaterWaves() : nullptr)
	{
		const UEnum* ModeEnum = StaticEnum<EWaterWaveDirectionMode>();
		for (int32 Index = 0; Index < ModeEnum->NumEnums() - 1; ++Index)
		{
			const EWaterWaveDirectionMode Mode = static_cast<EWaterWaveDirectionMode>(ModeEnum->GetValueByIndex(Index));
			if (!Source->SupportsDirectionMode(Mode))
			{
				RestrictedModes.Add(ModeEnum->GetNameStringByIndex(Index));
			}
		}
	}

	return RestrictedModes;
}
#endif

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
