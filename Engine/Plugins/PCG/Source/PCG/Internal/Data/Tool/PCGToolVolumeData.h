// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Data/Tool/PCGToolBaseData.h"

#include "PCGToolVolumeData.generated.h"

class AVolume;
class UBrushComponent;
class UBrushBuilder;

USTRUCT(BlueprintType, DisplayName = "Volume Tool Data")
struct FPCGInteractiveToolWorkingData_Volume : public FPCGInteractiveToolWorkingData
{
	GENERATED_BODY()
public:
	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "Working Data")
	TWeakObjectPtr<AVolume> Volume = nullptr;

	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "Working Data")
	TWeakObjectPtr<UBrushComponent> BrushComponent = nullptr;

#if WITH_EDITOR
public:
	virtual void OnToolStart(const FPCGInteractiveToolWorkingDataContext& Context) override;
	virtual void OnToolCancel(const FPCGInteractiveToolWorkingDataContext& Context) override;

private:
	virtual void InitializeInternal(const FPCGInteractiveToolWorkingDataContext& Context) override;

	UBrushComponent* FindOrCreateBrushComponent(const FPCGInteractiveToolWorkingDataContext& Context);
	virtual UBrushComponent* FindMatchingBrushComponent(const FPCGInteractiveToolWorkingDataContext& Context);
	virtual UBrushComponent* GenerateMatchingBrushComponent(const FPCGInteractiveToolWorkingDataContext& Context);
#endif

protected:
#if WITH_EDITORONLY_DATA
	UPROPERTY(Transient)
	TObjectPtr<UBrushComponent> OnToolStartBrushComponent = nullptr;

	UPROPERTY(Transient)
	TObjectPtr<UBrushBuilder> OnToolStartBrushBuilder = nullptr;

	UPROPERTY(Transient)
	FTransform OnToolStartVolumeTransform;
#endif
};