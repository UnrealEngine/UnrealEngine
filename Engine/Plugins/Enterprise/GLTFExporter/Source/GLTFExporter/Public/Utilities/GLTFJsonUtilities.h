// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Concepts/Enum.h"
#include "CoreMinimal.h"
#include "Json/GLTFJsonEnums.h"

#define UE_API GLTFEXPORTER_API

struct FGLTFJsonUtilities
{
	template <UE::CEnum EnumType>
	static int32 GetValue(EnumType Enum)
	{
		return static_cast<int32>(Enum);
	}

	static UE_API const TCHAR* GetValue(EGLTFJsonExtension Enum);
	static UE_API const TCHAR* GetValue(EGLTFJsonAlphaMode Enum);
	static UE_API const TCHAR* GetValue(EGLTFJsonMimeType Enum);
	static UE_API const TCHAR* GetValue(EGLTFJsonAccessorType Enum);
	static UE_API const TCHAR* GetValue(EGLTFJsonCameraType Enum);
	static UE_API const TCHAR* GetValue(EGLTFJsonLightType Enum);
	static UE_API const TCHAR* GetValue(EGLTFJsonInterpolation Enum);
	static UE_API const TCHAR* GetValue(EGLTFJsonTargetPath Enum);
	static UE_API const TCHAR* GetValue(EGLTFJsonShadingModel Enum);
};

#undef UE_API
