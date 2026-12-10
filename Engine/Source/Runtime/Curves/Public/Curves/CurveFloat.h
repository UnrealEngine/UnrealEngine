// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once 

#include "CoreMinimal.h"
#include "UObject/ObjectMacros.h"
#include "Curves/RichCurve.h"
#include "Curves/CurveBase.h"
#include "CurveFloat.generated.h"

#define UE_API CURVES_API

USTRUCT(BlueprintType, ScriptPackage=Engine)
struct FRuntimeFloatCurve
{
	GENERATED_USTRUCT_BODY()

	UPROPERTY(meta=(PythonReadWrite))
	FRichCurve EditorCurveData;

	UPROPERTY(EditAnywhere,Category=RuntimeFloatCurve)
	TObjectPtr<class UCurveFloat> ExternalCurve;

	UE_API FRuntimeFloatCurve();

	/** Get the current curve struct */
	UE_API FRichCurve* GetRichCurve();
	UE_API const FRichCurve* GetRichCurveConst() const;
};

UCLASS(BlueprintType, MinimalAPI, ScriptPackage=Engine)
class UCurveFloat : public UCurveBase
{
	GENERATED_UCLASS_BODY()

	/** Keyframe data */
	UPROPERTY(meta=(PythonReadWrite))
	FRichCurve FloatCurve;

	/** Flag to represent event curve */
	UPROPERTY()
	bool	bIsEventCurve;

	/** Evaluate this float curve at the specified time */
	UFUNCTION(BlueprintCallable, Category="Math|Curves")
	UE_API float GetFloatValue(float InTime) const;

	// Begin FCurveOwnerInterface
	UE_DEPRECATED_OVERRIDE(5.6, "Use version taking a TAdderReserverRef")
	UE_API virtual TArray<FRichCurveEditInfoConst> GetCurves() const override;
	UE_API virtual void GetCurves(TAdderReserverRef<FRichCurveEditInfoConst> Curves) const override;
	UE_API virtual TArray<FRichCurveEditInfo> GetCurves() override;
	UE_API virtual bool IsValidCurve( FRichCurveEditInfo CurveInfo ) override;

	/** Determine if Curve is the same */
	UE_API bool operator == (const UCurveFloat& Curve) const;
};

#undef UE_API

