// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "CascadeRendererSettings.h"

#include "Math/UnrealMathUtility.h"
#include "UObject/UnrealType.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(CascadeRendererSettings)

UCascadeRendererSettings::UCascadeRendererSettings(const FObjectInitializer& ObjectInitializer)
	: Super(ObjectInitializer)
{
	CategoryName = TEXT("Plugins");
	SectionName = TEXT("Cascade");
	GPUSimulationTextureSizeX = 1024;
	GPUSimulationTextureSizeY = 1024;
}

void UCascadeRendererSettings::PostInitProperties()
{
	Super::PostInitProperties();

#if WITH_EDITOR
	if (IsTemplate())
	{
		ImportConsoleVariableValues();
	}
#endif // #if WITH_EDITOR
}

#if WITH_EDITOR
void UCascadeRendererSettings::PostEditChangeProperty(FPropertyChangedEvent& PropertyChangedEvent)
{
	Super::PostEditChangeProperty(PropertyChangedEvent);

	if (PropertyChangedEvent.Property
		&& (PropertyChangedEvent.Property->GetFName() == GET_MEMBER_NAME_CHECKED(UCascadeRendererSettings, GPUSimulationTextureSizeX)
			|| PropertyChangedEvent.Property->GetFName() == GET_MEMBER_NAME_CHECKED(UCascadeRendererSettings, GPUSimulationTextureSizeY)))
	{
		// GPU sim texture dimensions must be power-of-two and within sensible bounds
		static const int32 MinGPUSimTextureSize = 32;
		static const int32 MaxGPUSimTextureSize = 8192;
		GPUSimulationTextureSizeX = FMath::RoundUpToPowerOfTwo(FMath::Clamp(GPUSimulationTextureSizeX, MinGPUSimTextureSize, MaxGPUSimTextureSize));
		GPUSimulationTextureSizeY = FMath::RoundUpToPowerOfTwo(FMath::Clamp(GPUSimulationTextureSizeY, MinGPUSimTextureSize, MaxGPUSimTextureSize));
	}
}
#endif // #if WITH_EDITOR
