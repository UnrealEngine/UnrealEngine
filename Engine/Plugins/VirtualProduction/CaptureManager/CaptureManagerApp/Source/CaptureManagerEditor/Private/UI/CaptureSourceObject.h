// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "UObject/ObjectMacros.h"

#include "CaptureSource.h"

#include "CaptureSourceObject.generated.h"

UENUM()
enum class EParamValueType
{
	Unknown,
	Bool,
	Integer,
	Double,
	String,
	ArrayBool,
	ArrayInteger,
	ArrayDouble,
	ArrayString
};

USTRUCT()
struct FCaptureSourceParamValue
{
	GENERATED_BODY()

	UPROPERTY()
	EParamValueType Type;

	UPROPERTY()
	bool BoolValue;

	UPROPERTY()
	int64 IntValue;

	UPROPERTY()
	double DoubleValue;

	UPROPERTY()
	FString StringValue;

	UPROPERTY()
	TArray<bool> ArrayBoolValue;

	UPROPERTY()
	TArray<int64> ArrayIntValue;

	UPROPERTY()
	TArray<double> ArrayDoubleValue;

	UPROPERTY()
	TArray<FString> ArrayStringValue;
};

USTRUCT()
struct FCaptureSourceInfo
{
	GENERATED_BODY()

	UPROPERTY()
	FString Name;

	UPROPERTY()
	FString FactoryId;

	UPROPERTY()
	TMap<FString, FCaptureSourceParamValue> ParamValues;
};


namespace UE::CaptureManager
{

FCaptureSourceParamValue CreateCaptureSourceParamValue(const FPropertyValue& InPropertyValue);
FPropertyValue CreateCaptureSourcePropertyValue(const FCaptureSourceParamValue& InParamValue);
FCaptureSourceInfo CreateCaptureSourceInfo(const FString& InFactoryId, const FString& InName, const TMap<FString, FPropertyValue>& InCreationParams);
TMap<FString, FPropertyValue> CreateCaptureSourceInfoParams(const TMap<FString, FCaptureSourceParamValue>& InSourceInfoParams);

}
