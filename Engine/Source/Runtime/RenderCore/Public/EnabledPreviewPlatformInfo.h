// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "CoreMinimal.h"
#include "RHIShaderPlatform.h"
#include "UObject/NameTypes.h"

struct FEnabledPreviewPlatformInfo
{
	bool bValid = false;
	EShaderPlatform ShaderPlatform = EShaderPlatform::SP_NumPlatforms;
	FName DeviceProfileName;

	bool operator==(const FEnabledPreviewPlatformInfo& Other) const
	{
		return Other.bValid == bValid
			&& Other.ShaderPlatform == ShaderPlatform
			&& Other.DeviceProfileName == DeviceProfileName;
	}
};

RENDERCORE_API void SetEnabledPreviewPlatformInfo(const FEnabledPreviewPlatformInfo& Info);

// Enabled means the platform is selected as the current preview platform but it may not be actively displayed
RENDERCORE_API bool GetEnabledPreviewPlatformInfo(FEnabledPreviewPlatformInfo& OutInfo);
