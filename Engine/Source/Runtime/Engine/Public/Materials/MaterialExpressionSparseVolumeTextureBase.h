// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "CoreMinimal.h"
#include "Materials/MaterialExpression.h"
#include "UObject/ObjectMacros.h"
#include "Materials/MaterialParameters.h"

#include "MaterialExpressionSparseVolumeTextureBase.generated.h"

#define UE_API ENGINE_API

class USparseVolumeTexture;
struct FMaterialParameterMetadata;

UCLASS(abstract, hidecategories = Object, MinimalAPI)
class UMaterialExpressionSparseVolumeTextureBase : public UMaterialExpression
{
	GENERATED_BODY()

public:

	/** The Sparse Volume Texture to sample. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = SparseVolumeTexture)
	TObjectPtr<USparseVolumeTexture> SparseVolumeTexture;

	//~ Begin UMaterialExpression Interface
#if WITH_EDITOR
	UE_API virtual UObject* GetReferencedTexture() const override;
	virtual bool CanReferenceTexture() const override { return true; }
#endif // WITH_EDITOR
	//~ End UMaterialExpression Interface
};

#undef UE_API
