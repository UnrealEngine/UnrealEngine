// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"
#include "Templates/Function.h"
#include "AttributeChannel.h"

namespace UE
{
namespace Geometry
{
namespace Spline
{

// Specialize TAttributeTypeTraits for all built-in types
//-------------------------------------------------------

// Basic types
template<> struct TAttributeTypeTraits<float> 
{ 
	static inline const FName Name = TEXT("Float");
};

template<> struct TAttributeTypeTraits<double> 
{ 
	static inline const FName Name = TEXT("Double");
};

template<> struct TAttributeTypeTraits<int32> 
{ 
	static inline const FName Name = TEXT("Int32");
};

template<> struct TAttributeTypeTraits<bool> 
{ 
	static inline const FName Name = TEXT("Bool");
};

// Math types
template<> struct TAttributeTypeTraits<FVector> 
{ 
	static inline const FName Name = TEXT("Vector");
};

template<> struct TAttributeTypeTraits<FVector2D> 
{ 
	static inline const FName Name = TEXT("Vector2D");
};

template<> struct TAttributeTypeTraits<FVector4> 
{ 
	static inline const FName Name = TEXT("Vector4");
};

template<> struct TAttributeTypeTraits<FQuat> 
{ 
	static inline const FName Name = TEXT("Quat");
};

template<> struct TAttributeTypeTraits<FRotator> 
{ 
	static inline const FName Name = TEXT("Rotator");
};

template<> struct TAttributeTypeTraits<FTransform> 
{ 
	static inline const FName Name = TEXT("Transform");
};

// Color types
template<> struct TAttributeTypeTraits<FLinearColor> 
{ 
	static inline const FName Name = TEXT("LinearColor");
};

template<> struct TAttributeTypeTraits<FColor> 
{ 
	static inline const FName Name = TEXT("Color");
};

// String types
template<> struct TAttributeTypeTraits<FName> 
{ 
	static inline const FName Name = TEXT("Name");
};

template<> struct TAttributeTypeTraits<FString> 
{ 
	static inline const FName Name = TEXT("String");
};

template<> struct TAttributeTypeTraits<FText> 
{ 
	static inline const FName Name = TEXT("Text");
};

} // namespace Spline
} // namespace Geometry
} // namesp