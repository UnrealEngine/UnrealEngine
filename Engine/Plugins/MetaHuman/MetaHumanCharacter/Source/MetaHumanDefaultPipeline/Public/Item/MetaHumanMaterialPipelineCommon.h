// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "MaterialTypes.h"
#include "Misc/TVariant.h"

#include "MetaHumanMaterialPipelineCommon.generated.h"

// Material parameters that can be changed at runtime
//
// A subset of EMaterialParameterType
UENUM()
enum class EMetaHumanRuntimeMaterialParameterType
{
	Toggle,
	Scalar,
	Vector,
	DoubleVector,
	Texture,
	TextureCollection,
	Font,
	RuntimeVirtualTexture,
	SparseVolumeTexture
};

USTRUCT()
struct FMetaHumanMaterialParameter
{
	GENERATED_BODY()

public:
	UPROPERTY(EditAnywhere, Category = "Material")
	FName InstanceParameterName;

	UPROPERTY(EditAnywhere, Category = "Material")
	FName SlotName;

	UPROPERTY(EditAnywhere, Category = "Material")
	FMaterialParameterInfo MaterialParameter;

	UPROPERTY(EditAnywhere, Category = "Material")
	EMetaHumanRuntimeMaterialParameterType ParameterType = EMetaHumanRuntimeMaterialParameterType::Scalar;

	UPROPERTY(EditAnywhere, Category = "Material")
	TMap<FName, FString> PropertyMetadata;
};

class UMaterialInstanceDynamic;
struct FInstancedPropertyBag;

namespace UE::MetaHuman::MaterialUtils
{
	void SetInstanceParameters(
		const TArray<FMetaHumanMaterialParameter>& InMaterialParameters,
		const TMap<FName, TObjectPtr<UMaterialInstanceDynamic>>& InMaterialInstanceMapping,
		const struct FInstancedPropertyBag& InParameters);

	void ParametersToPropertyBag(
		TNotNull<const UMaterialInstanceDynamic*> InMaterial,
		const TArray<FMetaHumanMaterialParameter>& InMaterialParameters,
		TFunction<bool(const FMetaHumanMaterialParameter&)> InFilterPred,
		FInstancedPropertyBag& OutProperties);
}