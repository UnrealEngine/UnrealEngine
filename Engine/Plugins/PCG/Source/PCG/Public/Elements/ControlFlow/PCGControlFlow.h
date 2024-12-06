// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "PCGSettings.h"

#include "PCGControlFlow.generated.h"

UCLASS(Abstract, BlueprintType, ClassGroup = (Procedural))
class PCG_API UPCGControlFlowSettings : public UPCGSettings
{
	GENERATED_BODY()

	//~Begin UPCGSettings interface
protected:
	virtual bool HasExecutionDependencyPin() const override { return false; }
	//~End UPCGSettings interface
};

USTRUCT(BlueprintType, meta = (Hidden))
struct PCG_API FEnumSelector
{
	GENERATED_BODY()

	UPROPERTY(DisplayName="Enum Class", meta=(PCG_NotOverridable))
	TObjectPtr<UEnum> Class = nullptr;

	UPROPERTY(DisplayName="Enum Value")
	int64 Value = 0;

	FText GetDisplayName() const;
	FString GetCultureInvariantDisplayName() const;
};

UENUM()
enum class EPCGControlFlowSelectionMode : uint8
{
	Integer,
	Enum,
	String
};

namespace PCGControlFlowConstants
{
	inline const FText SubtitleInt = NSLOCTEXT("FPCGControlFlow", "SubtitleInt", "Integer Selection");
	inline const FText SubtitleEnum = NSLOCTEXT("FPCGControlFlow", "SubtitleEnum", "Enum Selection");
	inline const FText SubtitleString = NSLOCTEXT("FPCGControlFlow", "SubtitleString", "String Selection");
	inline const FName DefaultPathPinLabel = TEXT("Default");
}
