// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.
// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"
#include "UObject/ObjectMacros.h"
#include "UObject/Object.h"
#include "UObject/ScriptMacros.h"
#include "Curves/CurveOwnerInterface.h"
#include "CurveBase.generated.h"

#define UE_API CURVES_API

/**
 * Defines a curve of interpolated points to evaluate over a given range
 */
UCLASS(abstract, BlueprintType, MinimalAPI, Partial, ScriptPackage=Engine)
class UCurveBase
	: public UObject
	, public FCurveOwnerInterface
{
	GENERATED_UCLASS_BODY()

	/** Get the time range across all curves */
	UFUNCTION(BlueprintCallable, Category="Math|Curves")
	UE_API void GetTimeRange(float& MinTime, float& MaxTime) const;
	UE_API void GetTimeRange(double& MinTime, double& MaxTime) const;		// LWC_TODO: Native workaround for FVector2D components

	/** Get the value range across all curves */
	UFUNCTION(BlueprintCallable, Category="Math|Curves")
	UE_API void GetValueRange(float& MinValue, float& MaxValue) const;
	UE_API void GetValueRange(double& MinValue, double& MaxValue) const;		// LWC_TODO: Native workaround for FVector2D components
	/** 
	 *	Create curve from CSV style comma-separated string.
	 *
	 * @param InString The input string to parse.
	 *	@return	Set of problems encountered while processing input
	 */
	UE_API TArray<FString> CreateCurveFromCSVString(const FString& InString);

	/** Reset all curve data */
	UE_API void ResetCurve();

public:

	//~ FCurveOwnerInterface interface

	UE_DEPRECATED_OVERRIDE(5.6, "Use version taking a TAdderReserverRef")
	virtual TArray<FRichCurveEditInfoConst> GetCurves() const override
	{
		TArray<FRichCurveEditInfoConst> Curves;
		return Curves;
	}

	virtual void GetCurves(TAdderReserverRef<FRichCurveEditInfoConst> Curves) const override
	{
		// @todo: remove this entire implementation, since the default behavior should be to not return anything,
		// once the GetCurves 5.6 deprecation gets removed
		PRAGMA_DISABLE_DEPRECATION_WARNINGS
		const TArray<FRichCurveEditInfoConst> TempCurves = GetCurves();
		PRAGMA_ENABLE_DEPRECATION_WARNINGS

		for (const FRichCurveEditInfoConst& TempCurve : TempCurves)
		{
			Curves.Add(TempCurve);
		}
	}

	virtual TArray<FRichCurveEditInfo> GetCurves() override
	{
		TArray<FRichCurveEditInfo> Curves;
		return Curves;
	}

	UE_API virtual void ModifyOwner() override;
	UE_API virtual TArray<const UObject*> GetOwners() const override;
	UE_API virtual void MakeTransactional() override;
	UE_API virtual void OnCurveChanged(const TArray<FRichCurveEditInfo>& ChangedCurveEditInfos) override;
	UE_API virtual void SetOnCurveChangedIsInteractive(bool bInteractive) override;

	virtual bool RepointCurveOwner(const FPackageReloadedEvent& InPackageReloadedEvent, FCurveOwnerInterface*& OutNewCurveOwner) const override
	{
		return RepointCurveOwnerAsset(InPackageReloadedEvent, this, OutNewCurveOwner);
	}

	virtual bool IsValidCurve(FRichCurveEditInfo CurveInfo) override
	{
		return false;
	};

public:

	//~ UObject interface

#if WITH_EDITORONLY_DATA

#if WITH_EDITOR
	UE_API virtual void PostEditChangeProperty(struct FPropertyChangedEvent& PropertyChangedEvent) override;
#endif

	// Delegate called whenever the curve data is updated
	DECLARE_MULTICAST_DELEGATE_TwoParams(FOnUpdateCurve, UCurveBase* /*Curve*/, EPropertyChangeType::Type /*ChangeType*/);
	FOnUpdateCurve OnUpdateCurve;

	bool bOnCurveUpdateInteractive = false;
#endif
};

#undef UE_API
