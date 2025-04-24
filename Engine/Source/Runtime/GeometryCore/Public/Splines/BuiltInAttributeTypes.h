// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"
#include "Templates/Function.h"
#include "ParameterizedTypes.h"
#include "Spline.h"
#include "SplineTypeId.h"

namespace UE
{
namespace Geometry
{
namespace Spline
{


// Specialize TSplineValueTypeTraits for all built-in types
//-------------------------------------------------------

// Basic types
template<> struct TSplineValueTypeTraits<float> 
{ 
	static inline const FName Name = TEXT("Float");
};

template<> struct TSplineValueTypeTraits<double> 
{ 
	static inline const FName Name = TEXT("Double");
};

template<> struct TSplineValueTypeTraits<int32> 
{ 
	static inline const FName Name = TEXT("Int32");
};

template<> struct TSplineValueTypeTraits<bool> 
{ 
	static inline const FName Name = TEXT("Bool");
};

// Math types
template<> struct TSplineValueTypeTraits<FVector3d> 
{ 
	static inline const FName Name = TEXT("Vector");
};

template<> struct TSplineValueTypeTraits<FVector2D> 
{ 
	static inline const FName Name = TEXT("Vector2D");
};

template<> struct TSplineValueTypeTraits<FVector3f> 
{ 
	static inline const FName Name = TEXT("Vector3f");
};
	
template<> struct TSplineValueTypeTraits<FVector4> 
{ 
	static inline const FName Name = TEXT("Vector4");
};

template<> struct TSplineValueTypeTraits<FQuat> 
{ 
	static inline const FName Name = TEXT("Quat");
};

template<> struct TSplineValueTypeTraits<FRotator> 
{ 
	static inline const FName Name = TEXT("Rotator");
};

template<> struct TSplineValueTypeTraits<FTransform> 
{ 
	static inline const FName Name = TEXT("Transform");
};

// Color types
template<> struct TSplineValueTypeTraits<FLinearColor> 
{ 
	static inline const FName Name = TEXT("LinearColor");
};

template<> struct TSplineValueTypeTraits<FColor> 
{ 
	static inline const FName Name = TEXT("Color");
};

// String types
template<> struct TSplineValueTypeTraits<FName> 
{ 
	static inline const FName Name = TEXT("Name");
};

template<> struct TSplineValueTypeTraits<FString> 
{ 
	static inline const FName Name = TEXT("String");
};

template<> struct TSplineValueTypeTraits<FText> 
{ 
	static inline const FName Name = TEXT("Text");
};

} // namespace Spline
} // namespace Geometry
} // namesp