// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Data/PCGSplineData.h"
#include "Data/Tool/PCGToolBaseData.h"

#include "PCGToolSplineData.generated.h"

/** The working data for splines. */
USTRUCT(BlueprintType, DisplayName = "Spline Tool Data")
struct FPCGInteractiveToolWorkingData_Spline : public FPCGInteractiveToolWorkingData
{
	GENERATED_BODY()
public:
	FPCGInteractiveToolWorkingData_Spline() = default;
	virtual ~FPCGInteractiveToolWorkingData_Spline() override = default;

	PCG_API virtual void InitializeRuntimeElementData(FPCGContext* InContext) const override;

	PCG_API virtual bool IsValid() const override;

	PCG_API USplineComponent* GetSplineComponent() const;

#if WITH_EDITOR
public:
	virtual void OnToolStart(const FPCGInteractiveToolWorkingDataContext& Context) override;
	virtual void OnToolCancel(const FPCGInteractiveToolWorkingDataContext& Context) override;
	virtual void OnResetToolDataRequested(const FPCGInteractiveToolWorkingDataContext& Context) override;
private:
	virtual void InitializeInternal(const FPCGInteractiveToolWorkingDataContext& Context) override;

private:
	USplineComponent* FindOrGenerateSplineComponent(const FPCGInteractiveToolWorkingDataContext& Context);

	virtual USplineComponent* FindMatchingSplineComponent(const FPCGInteractiveToolWorkingDataContext& Context);
	virtual USplineComponent* GenerateMatchingSplineComponent(const FPCGInteractiveToolWorkingDataContext& Context);
#endif

protected:
	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "Working Data")
	TWeakObjectPtr<USplineComponent> SplineComponent;

	UPROPERTY(Transient)
	TObjectPtr<USplineComponent> OnToolStartSplineComponent;
};

USTRUCT(BlueprintType, DisplayName = "Spline Surface Tool Data")
struct FPCGInteractiveToolWorkingData_SplineSurface : public FPCGInteractiveToolWorkingData_Spline
{
	GENERATED_BODY()

	FPCGInteractiveToolWorkingData_SplineSurface() = default;
	virtual ~FPCGInteractiveToolWorkingData_SplineSurface() override = default;

#if WITH_EDITOR
private:
	/** We look for and generate a closed spline component. */
	virtual USplineComponent* FindMatchingSplineComponent(const FPCGInteractiveToolWorkingDataContext& Context) override;
	virtual USplineComponent* GenerateMatchingSplineComponent(const FPCGInteractiveToolWorkingDataContext& Context) override;
#endif
};