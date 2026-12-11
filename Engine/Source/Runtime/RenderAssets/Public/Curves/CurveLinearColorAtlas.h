// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Engine/Texture2D.h"
#include "CurveLinearColorAtlas.generated.h"

#define UE_API RENDERASSETS_API

class UCurveLinearColor;

/** A texture with one row per gradient curve, baked from the curves in the editor. Materials sample a row by its curve's position. */
UCLASS(MinimalAPI, ScriptPackage=Engine)
class UCurveLinearColorAtlas : public UTexture2D
{
	GENERATED_UCLASS_BODY()

#if WITH_EDITORONLY_DATA
	// The editor data partial lives in another module, so it gets no generated access; it bakes the texture and tells materials about it
	friend struct FCurveAtlasEditorData;

	virtual FGuid BuildLightingGuid() override;
#endif

	UE_API bool GetCurveIndex(UCurveLinearColor* InCurve, int32& Index);

	UFUNCTION(BlueprintCallable, Category = "Math|Curves")
	UE_API bool GetCurvePosition(UCurveLinearColor* InCurve, float& Position);

	UPROPERTY(EditAnywhere, Category = "Curves")
	TArray<TObjectPtr<UCurveLinearColor>> GradientCurves;
};

#undef UE_API
