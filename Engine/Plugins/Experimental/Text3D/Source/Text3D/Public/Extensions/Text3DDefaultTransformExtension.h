// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Text3DTransformExtensionBase.h"
#include "Text3DTypes.h"
#include "Text3DDefaultTransformExtension.generated.h"

/** Extension that handles transform data for Text3D */
UCLASS(MinimalAPI, EditInlineNew)
class UText3DDefaultTransformExtension : public UText3DTransformExtensionBase
{
	GENERATED_BODY()

public:
	UFUNCTION(BlueprintCallable, Category = "Text3D|Transform")
	TEXT3D_API void SetLocationEnabled(bool bEnabled);

	bool GetLocationEnabled() const
	{
		return bLocationEnabled;
	}

	UFUNCTION(BlueprintCallable, Category = "Text3D|Transform")
	TEXT3D_API void SetLocationProgress(float Progress);

	float GetLocationProgress() const
	{
		return LocationProgress;
	}

	UFUNCTION(BlueprintCallable, Category = "Text3D|Transform")
	TEXT3D_API void SetLocationOrder(EText3DCharacterEffectOrder Order);

	EText3DCharacterEffectOrder GetLocationOrder() const
	{
		return LocationOrder;
	}

	UFUNCTION(BlueprintCallable, Category = "Text3D|Transform")
	TEXT3D_API void SetLocationRange(float Range);

	float GetLocationRange() const
	{
		return LocationRange;
	}

	UFUNCTION(BlueprintCallable, Category = "Text3D|Transform")
	TEXT3D_API void SetLocationDistance(const FVector& Distance);

	FVector GetLocationDistance() const
	{
		return LocationDistance;
	}

	UFUNCTION(BlueprintCallable, Category = "Text3D|Transform")
	TEXT3D_API void SetRotationEnabled(bool bEnabled);

	bool GetRotationEnabled() const
	{
		return bRotationEnabled;
	}

	UFUNCTION(BlueprintCallable, Category = "Text3D|Transform")
	TEXT3D_API void SetRotationProgress(float Progress);

	float GetRotationProgress() const
	{
		return RotationProgress;
	}

	UFUNCTION(BlueprintCallable, Category = "Text3D|Transform")
	TEXT3D_API void SetRotationOrder(EText3DCharacterEffectOrder Order);

	EText3DCharacterEffectOrder GetRotationOrder() const
	{
		return RotationOrder;
	}

	UFUNCTION(BlueprintCallable, Category = "Text3D|Transform")
	TEXT3D_API void SetRotationRange(float Range);

	float GetRotationRange() const
	{
		return RotationRange;
	}

	UFUNCTION(BlueprintCallable, Category = "Text3D|Transform")
	TEXT3D_API void SetRotationBegin(const FRotator& Value);

	FRotator GetRotationBegin() const
	{
		return RotationBegin;
	}

	UFUNCTION(BlueprintCallable, Category = "Text3D|Transform")
	TEXT3D_API void SetRotationEnd(const FRotator& Value);

	FRotator GetRotationEnd() const
	{
		return RotationEnd;
	}

	UFUNCTION(BlueprintCallable, Category = "Text3D|Transform")
	TEXT3D_API void SetScaleEnabled(bool bEnabled);

	bool GetScaleEnabled() const
	{
		return bScaleEnabled;
	}

	UFUNCTION(BlueprintCallable, Category = "Text3D|Transform")
	TEXT3D_API void SetScaleProgress(float Progress);

	float GetScaleProgress() const
	{
		return ScaleProgress;
	}

	UFUNCTION(BlueprintCallable, Category = "Text3D|Transform")
	TEXT3D_API void SetScaleOrder(EText3DCharacterEffectOrder Order);

	EText3DCharacterEffectOrder GetScaleOrder() const
	{
		return ScaleOrder;
	}

	UFUNCTION(BlueprintCallable, Category = "Text3D|Transform")
	TEXT3D_API void SetScaleRange(float Range);

	float GetScaleRange() const
	{
		return ScaleRange;
	}

	UFUNCTION(BlueprintCallable, Category = "Text3D|Transform")
	TEXT3D_API void SetScaleBegin(const FVector& Value);

	FVector GetScaleBegin() const
	{
		return ScaleBegin;
	}

	UFUNCTION(BlueprintCallable, Category = "Text3D|Transform")
	TEXT3D_API void SetScaleEnd(const FVector& Value);

	FVector GetScaleEnd() const
	{
		return ScaleEnd;
	}

protected:
	UText3DDefaultTransformExtension();

	//~ Begin UObject
#if WITH_EDITOR
	virtual void PostEditChangeProperty(FPropertyChangedEvent& InEvent) override;
#endif
	//~ End UObject

	//~ Begin UText3DTransformExtensionBase
	virtual void ApplyTransform(uint32 InGlyphIndex, uint32 InGlyphCount, FTransform& InGlyphTransform) override;
	//~ End UText3DTransformExtensionBase

	void OnTransformOptionsChanged();
	float GetEffectValue(int32 Index, int32 Total, EText3DCharacterEffectOrder Order, float Progress, float Range);
	void GetLineParameters(float Range, EText3DCharacterEffectOrder Order, int32 Total, float & EffectOut, float & StripOut);
	int32 GetEffectPosition(int32 Index, int32 Total, EText3DCharacterEffectOrder Order);

	// Location

	UPROPERTY(EditAnywhere, Getter="GetLocationEnabled", Setter="SetLocationEnabled", Category = "Transform")
	bool bLocationEnabled = false;

	UPROPERTY(EditAnywhere, Getter, Setter, Category = "Transform", meta = (EditCondition = "bLocationEnabled", EditConditionHides, ClampMin = 0, ClampMax = 100))
	float LocationProgress = 0.f;

	UPROPERTY(EditAnywhere, Getter, Setter, Category = "Transform", meta = (EditCondition = "bLocationEnabled", EditConditionHides))
	EText3DCharacterEffectOrder LocationOrder = EText3DCharacterEffectOrder::Normal;

	UPROPERTY(EditAnywhere, Getter, Setter, Category = "Transform", meta = (EditCondition = "bLocationEnabled", EditConditionHides, ClampMin = 0, ClampMax = 100))
	float LocationRange = 50.f;

	UPROPERTY(EditAnywhere, Getter, Setter, Category = "Transform", meta = (EditCondition = "bLocationEnabled", EditConditionHides))
	FVector LocationDistance = FVector(100.f, 0.f, 0.f);

	// Rotate

	UPROPERTY(EditAnywhere, Getter="GetRotationEnabled", Setter="SetRotationEnabled", Category = "Transform")
	bool bRotationEnabled = false;

	UPROPERTY(EditAnywhere, Getter, Setter, Category = "Transform", meta = (EditCondition = "bRotationEnabled", EditConditionHides, ClampMin = 0, ClampMax = 100))
	float RotationProgress = 0.0f;

	UPROPERTY(EditAnywhere, Getter, Setter, Category = "Transform", meta = (EditCondition = "bRotationEnabled", EditConditionHides))
	EText3DCharacterEffectOrder RotationOrder = EText3DCharacterEffectOrder::Normal;

	UPROPERTY(EditAnywhere, Getter, Setter, Category = "Transform", meta = (EditCondition = "bRotationEnabled", EditConditionHides, ClampMin = 0, ClampMax = 100))
	float RotationRange = 50.f;

	UPROPERTY(EditAnywhere, Getter, Setter, Category = "Transform", meta = (EditCondition = "bRotationEnabled", EditConditionHides))
	FRotator RotationBegin = FRotator(-90.f, 0.f, 0.f);

	UPROPERTY(EditAnywhere, Getter, Setter, Category = "Transform", meta = (EditCondition = "bRotationEnabled", EditConditionHides))
	FRotator RotationEnd = FRotator(0.f, 0.f, 0.f);

	// Scale

	UPROPERTY(EditAnywhere, Getter="GetScaleEnabled", Setter="SetScaleEnabled", Category = "Transform")
	bool bScaleEnabled = false;

	UPROPERTY(EditAnywhere, Getter, Setter, Category = "Transform", meta = (EditCondition = "bScaleEnabled", EditConditionHides, ClampMin = 0, ClampMax = 100))
	float ScaleProgress = 0.f;

	UPROPERTY(EditAnywhere, Getter, Setter, Category = "Transform", meta = (EditCondition = "bScaleEnabled", EditConditionHides))
	EText3DCharacterEffectOrder ScaleOrder = EText3DCharacterEffectOrder::Normal;

	UPROPERTY(EditAnywhere, Getter, Setter, Category = "Transform", meta = (EditCondition = "bScaleEnabled", EditConditionHides, ClampMin = 0, ClampMax = 100))
	float ScaleRange = 50.f;

	UPROPERTY(EditAnywhere, Getter, Setter, Category = "Transform", meta = (EditCondition = "bScaleEnabled", EditConditionHides, ClampMin = 0))
	FVector ScaleBegin = FVector(1.f, 0.f, 0.f);

	UPROPERTY(EditAnywhere, Getter, Setter, Category = "Transform", meta = (EditCondition = "bScaleEnabled", EditConditionHides, ClampMin = 0))
	FVector ScaleEnd = FVector::OneVector;
};
