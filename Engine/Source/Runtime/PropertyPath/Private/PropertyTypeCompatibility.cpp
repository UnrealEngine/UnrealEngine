// Copyright Epic Games, Inc. All Rights Reserved.

#include "PropertyTypeCompatibility.h"
#include "Math/InterpCurvePoint.h"

template<>
bool IsConcreteTypeCompatibleWithReflectedType_Impl<FInterpCurvePoint<float>>(FProperty* Property)
{
	return IsConcreteTypeCompatibleWithReflectedType_BuiltInStruct<FInterpCurvePoint<float>>(Property);
}

template<>
bool IsConcreteTypeCompatibleWithReflectedType_Impl<FInterpCurvePoint<FVector>>(FProperty* Property)
{
	return IsConcreteTypeCompatibleWithReflectedType_BuiltInStruct<FInterpCurvePoint<FVector>>(Property);
}

template<>
bool IsConcreteTypeCompatibleWithReflectedType_Impl<FInterpCurvePoint<FVector2D>>(FProperty* Property)
{
	return IsConcreteTypeCompatibleWithReflectedType_BuiltInStruct<FInterpCurvePoint<FVector2D>>(Property);
}

template<>
bool IsConcreteTypeCompatibleWithReflectedType_Impl<FInterpCurvePoint<FQuat>>(FProperty* Property)
{
	return IsConcreteTypeCompatibleWithReflectedType_BuiltInStruct<FInterpCurvePoint<FQuat>>(Property);
}

template<>
bool IsConcreteTypeCompatibleWithReflectedType_Impl<FInterpCurvePoint<FTwoVectors>>(FProperty* Property)
{
	return IsConcreteTypeCompatibleWithReflectedType_BuiltInStruct<FInterpCurvePoint<FTwoVectors>>(Property);
}

template<>
bool IsConcreteTypeCompatibleWithReflectedType_Impl<FInterpCurvePoint<FLinearColor>>(FProperty* Property)
{
	return IsConcreteTypeCompatibleWithReflectedType_BuiltInStruct<FInterpCurvePoint<FLinearColor>>(Property);
}
