// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"
#include "Splines/InterpolationPolicies.h"
#include "Splines/ChannelTypeRegistry.h"
#include "Splines/BuiltInAttributeTypes.h"
#include "Splines/PolyBezierSpline.h"

namespace UE
{
namespace Geometry
{
namespace Spline
{

/**
 * Simple custom attribute type for splines
 * Demonstrates the minimum requirements for a custom attribute type
 */
struct FFoo
{
    // A simple float value attribute
    float Value = 0.0f;
    
    // Constructor
    FFoo() = default;
    
    // Constructor with value
    explicit FFoo(float InValue) : Value(InValue) {}
    
    // Serialization support
    bool Serialize(FArchive& Ar)
    {
        Ar << Value;
        return true;
    }
        
    friend FArchive& operator<<(FArchive& Ar, FFoo& Foo)
    {
        Foo.Serialize(Ar);
        return Ar;
    }

	bool operator==(const FFoo& Other) const
    {
    	return Value == Other.Value;
    }
    
};

// Register the type with the attribute system by defining a specialization
// of TAttributeTypeTraits with a Name field
template<> struct TAttributeTypeTraits<FFoo> 
{ 
    static inline const FName Name = TEXT("Foo");
};

// Define a specialization of TSplineInterpolationPolicy to handle
// interpolation for this type
template<>
class TSplineInterpolationPolicy<FFoo>
{
public:
    // Basic parameter-based interpolation
    static FFoo Interpolate(TArrayView<const FFoo* const> Window, float Parameter)
    {
        if (Window.Num() < 2)
        {
            return Window.Num() == 1 ? *Window[0] : FFoo();
        }
        
        // Linear interpolation
        return FFoo(FMath::Lerp(Window[0]->Value, Window[1]->Value, Parameter));
    }
    
    // Window-based interpolation for spline implementations
    static FFoo InterpolateWithBasis(TArrayView<const FFoo* const> Window, TArrayView<const float> Basis)
    {
        if (Window.Num() == 0 || Basis.Num() == 0)
        {
            return FFoo();
        }
        
        // Weighted sum of values
        float Result = 0.0f;
        
        for (int32 i = 0; i < FMath::Min(Window.Num(), Basis.Num()); ++i)
        {
            Result += Window[i]->Value * Basis[i];
        }
        
        return FFoo(Result);
    }
    
    // Template-based n-th derivative calculation
    template<int32 Order>
    static FFoo EvaluateDerivative(TArrayView<const FFoo* const> Window, float Parameter)
    {
        if (Order == 0)
        {
            return Interpolate(Window, Parameter);
        }
        
        // For first derivative
        if (Order == 1 && Window.Num() >= 2)
        {
            // Basic first derivative for linear interpolation
            return FFoo((Window[1]->Value - Window[0]->Value));
        }
        
        // Higher order derivatives (could be more sophisticated)
        return FFoo(0.0f);
    }
};

// Example function demonstrating the FFoo type with a PolyBezier spline (this would typically go in a .cpp file)
void CreatePolyBezierWithFooAttributes()
{
	// This is optional though, as the type will be registered when it is first used via Spline.CreateAttributeChannel<FFoo>()
	FChannelTypeRegistry::RegisterType<FFoo>();

	// Create a PolyBezier spline with a single segment
	FPolyBezierSpline3d Spline = FPolyBezierSpline3d::CreateLine(
		FVector(0, 0, 0),
		FVector(100, 100, 0)
	);

	// Create an attribute channel of our custom FFoo type
	Spline.CreateAttributeChannel<FFoo>("FooValues");

	// Add some FFoo values at specific parameters
	Spline.AddAttributeValue<FFoo>("FooValues", FFoo(0.0f), 0.0f);   // Start point
	Spline.AddAttributeValue<FFoo>("FooValues", FFoo(1.0f), 1.0f);   // End point

	// Add another segment
	Spline.AppendBezierSegment(
		FVector(150, 50, 0),   // First control point
		FVector(150, -50, 0),  // Second control point 
		FVector(200, 0, 0)     // End point
	);

	// Add FFoo value for the end of the second segment
	Spline.AddAttributeValue<FFoo>("FooValues", FFoo(0.5f), 2.0f);

	// Evaluate at various points
	for (float t = 0.0f; t <= 1.0f; t += 0.1f)
	{
		FVector Position = Spline.Evaluate(t);
		FFoo Foo = Spline.EvaluateAttribute<FFoo>("FooValues", t);
    
		UE_LOG(LogTemp, Display, TEXT("At t=%.1f: Position=(%.1f, %.1f, %.1f), Foo=%.2f"),
			t, Position.X, Position.Y, Position.Z, Foo.Value);
	}
}

} // end namespace UE::Geometry::Spline
} // end namespace UE::Geometry
} // end namespace UE
