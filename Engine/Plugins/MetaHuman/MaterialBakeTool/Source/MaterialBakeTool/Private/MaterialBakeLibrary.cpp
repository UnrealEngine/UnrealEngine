// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "MaterialBakeLibrary.h"

#include "MaterialBakeAsset.h"
#include "MaterialBakeToolLog.h"

#include "Logging/StructuredLog.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(MaterialBakeLibrary)

FMaterialBakeResult UMaterialBakeLibrary::Bake(const UMaterialBakeAsset* Asset, const FMaterialBakeOptions& Options)
{
	if (Asset == nullptr)
	{
		FMaterialBakeResult Result;
		Result.Errors.Add(TEXT("Bake was called with no bake asset."));
		UE_LOGFMT(LogMaterialBakeTool, Error, "{Message}", Result.Errors.Last());
		return Result;
	}

	return UE::MaterialBakeTool::BakeAsset(*Asset, Options);
}
