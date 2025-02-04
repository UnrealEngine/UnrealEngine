// Copyright Epic Games, Inc. All Rights Reserved.

#include "CaptureSourceObject.h"

namespace UE::CaptureManager
{

FCaptureSourceParamValue CreateCaptureSourceParamValue(const FPropertyValue& InPropertyValue)
{
	FCaptureSourceParamValue ParamValue;

	if (InPropertyValue.IsType<bool>())
	{
		ParamValue.Type = EParamValueType::Bool;
		ParamValue.BoolValue = InPropertyValue.Get<bool>();
	}
	else if (InPropertyValue.IsType<int64>())
	{
		ParamValue.Type = EParamValueType::Integer;
		ParamValue.IntValue = InPropertyValue.Get<int64>();
	}
	else if (InPropertyValue.IsType<double>())
	{
		ParamValue.Type = EParamValueType::Double;
		ParamValue.DoubleValue = InPropertyValue.Get<double>();
	}
	else if (InPropertyValue.IsType<FString>())
	{
		ParamValue.Type = EParamValueType::String;
		ParamValue.StringValue = InPropertyValue.Get<FString>();
	}
	else if (InPropertyValue.IsType<TArray<bool>>())
	{
		ParamValue.Type = EParamValueType::ArrayBool;
		ParamValue.ArrayBoolValue = InPropertyValue.Get<TArray<bool>>();
	}
	else if (InPropertyValue.IsType<TArray<int64>>())
	{
		ParamValue.Type = EParamValueType::ArrayInteger;
		ParamValue.ArrayIntValue = InPropertyValue.Get<TArray<int64>>();
	}
	else if (InPropertyValue.IsType<TArray<double>>())
	{
		ParamValue.Type = EParamValueType::ArrayDouble;
		ParamValue.ArrayDoubleValue = InPropertyValue.Get<TArray<double>>();
	}
	else if (InPropertyValue.IsType<TArray<FString>>())
	{
		ParamValue.Type = EParamValueType::ArrayString;
		ParamValue.ArrayStringValue = InPropertyValue.Get<TArray<FString>>();
	}
	else
	{
		ParamValue.Type = EParamValueType::Unknown;
	}

	return ParamValue;
}

FPropertyValue CreateCaptureSourcePropertyValue(const FCaptureSourceParamValue& InParamValue)
{
	FPropertyValue PropertyValue;

	if (InParamValue.Type == EParamValueType::Bool)
	{
		PropertyValue.Set<bool>(InParamValue.BoolValue);
	}
	else if (InParamValue.Type == EParamValueType::Integer)
	{
		PropertyValue.Set<int64>(InParamValue.IntValue);
	}
	else if (InParamValue.Type == EParamValueType::Double)
	{
		PropertyValue.Set<double>(InParamValue.DoubleValue);
	}
	else if (InParamValue.Type == EParamValueType::String)
	{
		PropertyValue.Set<FString>(InParamValue.StringValue);
	}
	else if (InParamValue.Type == EParamValueType::ArrayBool)
	{
		PropertyValue.Set<TArray<bool>>(InParamValue.ArrayBoolValue);
	}
	else if (InParamValue.Type == EParamValueType::ArrayInteger)
	{
		PropertyValue.Set<TArray<int64>>(InParamValue.ArrayIntValue);
	}
	else if (InParamValue.Type == EParamValueType::ArrayDouble)
	{
		PropertyValue.Set<TArray<double>>(InParamValue.ArrayDoubleValue);
	}
	else if (InParamValue.Type == EParamValueType::ArrayString)
	{
		PropertyValue.Set<TArray<FString>>(InParamValue.ArrayStringValue);
	}
	else
	{
		PropertyValue.Set<FEmptyVariantState>(FEmptyVariantState());
	}

	return PropertyValue;
}

FCaptureSourceInfo CreateCaptureSourceInfo(const FString& InFactoryId, const FString& InName, const TMap<FString, FPropertyValue>& InCreationParams)
{
	FCaptureSourceInfo CaptureSourceInfo;

	CaptureSourceInfo.FactoryId = InFactoryId;
	CaptureSourceInfo.Name = InName;

	for (const TPair<FString, FPropertyValue>& CreationParam : InCreationParams)
	{
		CaptureSourceInfo.ParamValues.Add(CreationParam.Key, CreateCaptureSourceParamValue(CreationParam.Value));
	}

	return CaptureSourceInfo;
}

TMap<FString, FPropertyValue> CreateCaptureSourceInfoParams(const TMap<FString, FCaptureSourceParamValue>& InSourceInfoParams)
{
	TMap<FString, FPropertyValue> InfoParams;

	for (const TPair<FString, FCaptureSourceParamValue>& ParamValue : InSourceInfoParams)
	{
		InfoParams.Add(ParamValue.Key, CreateCaptureSourcePropertyValue(ParamValue.Value));
	}

	return InfoParams;
}

}