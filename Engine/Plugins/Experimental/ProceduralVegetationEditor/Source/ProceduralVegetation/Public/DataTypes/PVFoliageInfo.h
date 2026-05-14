// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"

#include "UObject/SoftObjectPtr.h"

#include "PVFoliageInfo.generated.h"

USTRUCT()
struct FPVDistributionConditions
{
	GENERATED_BODY()

	UPROPERTY(EditAnywhere, Category="Info", meta=(ClampMin=0.0f, ClampMax=1.0f, UIMin=0.0f, UIMax=1.0f, Tooltip=""))
	float Light = 0.0f;

	UPROPERTY(EditAnywhere, Category="Info", meta=(ClampMin=0.0f, ClampMax=1.0f, UIMin=0.0f, UIMax=1.0f, Tooltip=""))
	float Scale = 0.0f;

	UPROPERTY(EditAnywhere, Category="Info", meta=(ClampMin=0.0f, ClampMax=1.0f, UIMin=0.0f, UIMax=1.0f, Tooltip=""))
	float UpAlignment = 0.0f;

	UPROPERTY(EditAnywhere, Category="Info", meta=(ClampMin=0.0f, ClampMax=1.0f, UIMin=0.0f, UIMax=1.0f, Tooltip=""))
	float Health = 0.0f;

	UPROPERTY(EditAnywhere, Category="Info", meta=(Tooltip=""))
	bool Tip = false;

	UPROPERTY(EditAnywhere, Category="Info", meta=(ClampMin=0.0f, ClampMax=1.0f, UIMin=0.0f, UIMax=1.0f, Tooltip=""))
	float Height = 0.0f;

	UPROPERTY(EditAnywhere, Category="Info", meta=(ClampMin=0.0f, ClampMax=1.0f, UIMin=0.0f, UIMax=1.0f, Tooltip=""))
	float Generation = 0.0f;

	FString ToString() const
	{
		return FString::Printf(
			TEXT("Light = %f, Scale = %f, UpAlignment = %f, Health = %f, Tip = %s, Height = %f, Generation = %f"),
			Light,
			Scale,
			UpAlignment,
			Health,
			Tip ? TEXT("True") : TEXT("False"),
			Height,
			Generation
		);
	}
};

USTRUCT()
struct FPVFoliageInfo
{
	GENERATED_BODY()

	UPROPERTY(EditAnywhere, Category = "Info")
	bool bUseAsMask = false;
	
	UPROPERTY(EditAnywhere, Category = "Info", meta = (EditCondition="!bUseAsMask", EditConditionHides, AllowedClasses = "/Script/Engine.StaticMesh,/Script/Engine.SkeletalMesh"))
	TSoftObjectPtr<UObject> Mesh;

	UPROPERTY(EditAnywhere, Category="Info", meta=(ShowInnerProperties, FullyExpand="true", Tooltip=""))
	FPVDistributionConditions Attributes;

	bool IsValid() const
	{
		// Asset is loaded and pointer is valid
		// Path is valid, but asset is NOT loaded yet
		return Mesh.IsValid() || Mesh.ToSoftObjectPath().IsValid();
	}
};
