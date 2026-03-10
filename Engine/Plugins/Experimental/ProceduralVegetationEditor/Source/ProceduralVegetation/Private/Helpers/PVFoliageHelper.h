// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"
#include "GeometryCollection/ManagedArrayCollection.h"
#include "Misc/EnumRange.h"

#include "PVFoliageHelper.generated.h"


UENUM()
enum class EFoliageDistributionCondition : uint8
{
	Light,
	Scale,
	UpAlignment,
	Tip,
	Health,
	Count UMETA(Hidden),
	None UMETA(Hidden),
};
 
ENUM_RANGE_BY_COUNT(EFoliageDistributionCondition, EFoliageDistributionCondition::Count)

USTRUCT()
struct FPVFoliageDistributionConditionSettings
{
	GENERATED_BODY()
 
	UPROPERTY(EditAnywhere, Category="ConditionSettings", meta=(ClampMin=0.0f, ClampMax=1.0f, UIMin=0.0f, UIMax=1.0f, Tooltip=""))
	float Weight = 1.0f;
 
	UPROPERTY(EditAnywhere, Category="ConditionSettings", meta=(ClampMin=-1.0f, ClampMax=1.0f, UIMin=-1.0f, UIMax=1.0f, Tooltip=""))
	float Offset = 0.0f;
 
	FString ToString() const
	{
		return FString::Printf(TEXT("Weight = %f, Offset = %f"), Weight, Offset);
	}
};
 
 
USTRUCT()
struct FPVFoliageDistributionConditions
{
	GENERATED_BODY()
 
	UPROPERTY(EditAnywhere, Category="ConditionSettings", meta=(ClampMin=0.0f, ClampMax=1.0f, UIMin=0.0f, UIMax=1.0f, Tooltip=""))
	float CutoffThreshold = 0.3f;
 
	UPROPERTY(EditAnywhere, Category="ConditionSettings", meta=(ClampMin=1, ClampMax=10, UIMin=0, UIMax=10, Tooltip=""))
	int32 MinimumCandidates = 1;
	
	UPROPERTY(EditAnywhere, Category="ConditionSettings", meta=(PinHiddenByDefault, InlineEditConditionToggle))
	bool bActivateLight = false;
 
	UPROPERTY(EditAnywhere, Category="ConditionSettings", meta=(EditCondition="bActivateLight", Tooltip=""))
	FPVFoliageDistributionConditionSettings Light;
 
	UPROPERTY()
	bool bActivateScale = false;
 
	UPROPERTY()
	FPVFoliageDistributionConditionSettings Scale;
 
	UPROPERTY(EditAnywhere, Category="ConditionSettings", meta=(PinHiddenByDefault, InlineEditConditionToggle))
	bool bActivateUpAlignment = false;
 
	UPROPERTY(EditAnywhere, Category="ConditionSettings", meta=(EditCondition="bActivateUpAlignment", Tooltip=""))
	FPVFoliageDistributionConditionSettings UpAlignment;
 
	UPROPERTY(EditAnywhere, Category="ConditionSettings", meta=(PinHiddenByDefault, InlineEditConditionToggle))
	bool bActivateTip = false;
	
	UPROPERTY(EditAnywhere, Category="ConditionSettings", meta=(EditCondition="bActivateTip", Tooltip=""))
	FPVFoliageDistributionConditionSettings Tip;
 
	UPROPERTY(EditAnywhere, Category="ConditionSettings", meta=(PinHiddenByDefault, InlineEditConditionToggle))
	bool bActivateHealth = false;
	
	UPROPERTY(EditAnywhere, Category="ConditionSettings", meta=(EditCondition="bActivateHealth", Tooltip=""))
	FPVFoliageDistributionConditionSettings Health;
 
	bool HasActiveCondition() const;
 
	bool IsActiveCondition(const EFoliageDistributionCondition InCondition) const;
 
	void SetConditionState(const EFoliageDistributionCondition InCondition, const bool InNewState);
 
	FPVFoliageDistributionConditionSettings* GetSettings(const EFoliageDistributionCondition InCondition);
 
	bool GetSettings(const EFoliageDistributionCondition InCondition, FPVFoliageDistributionConditionSettings& OutSettings) const;
};


USTRUCT()
struct FPVFoliageAttributes
{
	GENERATED_BODY()
 
	UPROPERTY(EditAnywhere, Category="Info", meta=(ClampMin=0.0f, ClampMax=1.0f, UIMin=0.0f, UIMax=1.0f, Tooltip=""))
	float Light = 0.0f;
 
	UPROPERTY()
	float Scale = 0.0f;
 
	UPROPERTY(EditAnywhere, Category="Info", meta=(ClampMin=0.0f, ClampMax=1.0f, UIMin=0.0f, UIMax=1.0f, Tooltip=""))
	float UpAlignment = 0.0f;
 
	UPROPERTY(EditAnywhere, Category="Info", meta=(ClampMin=0.0f, ClampMax=1.0f, UIMin=0.0f, UIMax=1.0f, Tooltip=""))
	float Health = 0.0f;
 
	UPROPERTY(EditAnywhere, Category="Info", meta=(Tooltip=""))
	bool Tip = false;
 
	float GetAttributeValue(const EFoliageDistributionCondition InCondition) const;
 
	FString ToString() const;
};


USTRUCT()
struct FPVFoliageInfo
{
	GENERATED_BODY()
	
	UPROPERTY(EditAnywhere, Category = "Info", meta = (AllowedClasses = "/Script/Engine.StaticMesh,/Script/Engine.SkeletalMesh"))
	TSoftObjectPtr<UObject> Mesh;
 
	UPROPERTY(EditAnywhere, Category="Info", meta=(ShowInnerProperties, FullyExpand="true", Tooltip=""))
	FPVFoliageAttributes Attributes;
 
	bool IsValid() const
	{
		// Asset is loaded and pointer is valid
		// Path is valid, but asset is NOT loaded yet
		return Mesh.IsValid() || Mesh.ToSoftObjectPath().IsValid(); 
	}
};

namespace PV::DistributionConditionUtils
{
	struct FConditionAttributes
	{
		TArray<float> UpAlignment;
		TArray<float> Light;
		TArray<float> Scale;
		TArray<float> Tip;
		TArray<float> Health;
	
 
		float GetConditionValue(EFoliageDistributionCondition InCondition, const int Index) const;
	};
	
	struct FNormalizedPointCaches
	{
		TArray<float> PScales;
		TArray<float> Light;
		TArray<float> Health;
		bool bHasPScales = false;
		bool bHasLight  = false;
		bool bHasHealth = false;

		void Reset(const int32 NumPoints);
	};

	struct FBuildOptions
	{
		bool bComputePScales = true;
		bool bComputeLight  = true;
		bool bComputeHealth = true;
	};

	FORCEINLINE float UpAlignmentNormalized(const FVector3f& ApicalDirection)
	{
		const float Dot = FVector3f::DotProduct(ApicalDirection.GetSafeNormal(), FVector3f::UpVector);
		
		return FMath::GetMappedRangeValueClamped(
			FVector2f(-1.0f, 1.0f), 
			FVector2f(0.0f, 1.0f), 
			Dot);
	}

	FORCEINLINE float Tip(const bool bIsTip)
	{
		return bIsTip ? 1.0f : 0.0f;
	}

	void BuildNormalizedPointCaches(
		const FManagedArrayCollection& Collection,
		const FBuildOptions& Options,
		FNormalizedPointCaches& OutCaches);

	namespace ConditionPicker
	{
		struct FPointConditionSample
		{
			float Light = 0.0f;
			float Scale = 0.0f;
			float UpAlignment = 0.0f;
			float Tip = 0.0f;
			float Health = 0.0f;

			FORCEINLINE float Get(EFoliageDistributionCondition Condition) const
			{
				switch (Condition)
				{
				case EFoliageDistributionCondition::Light:
					return Light;
				case EFoliageDistributionCondition::Scale:
					return Scale;
				case EFoliageDistributionCondition::UpAlignment:
					return UpAlignment;
				case EFoliageDistributionCondition::Tip:
					return Tip;
				case EFoliageDistributionCondition::Health:
					return Health;
				default:
					return 0.0f;
				}
			}
		};
	
		using FCandidateValueGetter = TFunctionRef<float(int32, EFoliageDistributionCondition)>;

		using FCandidateValidFn = TFunctionRef<bool(int32)>;

		int32 PickCandidateIndex(
			const int32 NumCandidates,
			const FPVFoliageDistributionConditions& DistributionConditions,
			const FPointConditionSample& PointSample,
			const FRandomStream& RandomStream,
			const FCandidateValueGetter& GetCandidateValue,
			const FCandidateValidFn& IsCandidateValid);
		
		int32 PickCandidateIndex(
			const int32 NumCandidates,
			const FPVFoliageDistributionConditions& DistributionConditions,
			const FPointConditionSample& PointSample,
			const FRandomStream& RandomStream,
			const FCandidateValueGetter& GetCandidateValue);
	
		bool GetActiveConditionSettings(
			const FPVFoliageDistributionConditions& DistributionConditions,
			const EFoliageDistributionCondition Condition,
			FPVFoliageDistributionConditionSettings& OutSettings);
	}
}

namespace PV::DistributionHelper
{
	struct FAttachmentPoint
	{
		int32 BranchIndex;
		int32 PointIndexA;
		int32 PointIndexB;
		float PointAlpha;
		FVector3f Position;
		FVector3f UpDirection;
		FVector3f NormalDirection;

		float Scale;
		float LengthFromRoot;
		bool bIsTipInstance;
		int32 TipPointIndex;

		DistributionConditionUtils::ConditionPicker::FPointConditionSample ConditionSample;
	};
}