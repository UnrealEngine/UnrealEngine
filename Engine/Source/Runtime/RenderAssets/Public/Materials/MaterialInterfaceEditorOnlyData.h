// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "CoreMinimal.h"
#include "StaticParameterSet.h"
#include "Templates/SharedPointer.h"
#include "UObject/Object.h"
#include "UObject/ObjectMacros.h"

#include "MaterialInterfaceEditorOnlyData.generated.h"

#define UE_API RENDERASSETS_API

struct FMaterialCachedExpressionEditorOnlyData;

UCLASS(Optional, MinimalAPI)
class UMaterialInterfaceEditorOnlyData : public UObject
{
	GENERATED_BODY()
public:
	UE_API UMaterialInterfaceEditorOnlyData();
	UE_API UMaterialInterfaceEditorOnlyData(FVTableHelper& Helper);
	UE_API virtual ~UMaterialInterfaceEditorOnlyData();

	//~ Begin UObject Interface.
	UE_API virtual void Serialize(FArchive& Ar) override;
	//~ End UObject Interface.

	TSharedPtr<FMaterialCachedExpressionEditorOnlyData> CachedExpressionData;

	/** Set if CachedExpressionData was loaded from disk, should typically be true when running with cooked data, and false in the editor */
	bool bLoadedCachedExpressionData = false;
};

UCLASS(MinimalAPI, Optional)
class UMaterialInstanceEditorOnlyData : public UMaterialInterfaceEditorOnlyData
{
	GENERATED_BODY()
public:
	UPROPERTY()
	FStaticParameterSetEditorOnlyData StaticParameters;
};

#undef UE_API
