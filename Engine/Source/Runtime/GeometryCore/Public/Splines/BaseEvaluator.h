// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"
#include "InterpolationPolicies.h"
#include "SplineMath.h"
DEFINE_LOG_CATEGORY_STATIC(LogSpline, Log, All);

namespace UE
{
namespace Geometry
{
namespace Spline
{

/** 
 * Enum for handling out-of-bounds parameter values
 */
enum class EOutOfBoundsHandlingMode
{
	Zero,       // Null out the values outside of the bounds
	Constant,   // Choose the nearest of the first/last value
	Cycle       // Repeat the curve indefinitely (mod of the parameter space)
};
	
/**
 * Base evaluator class providing parameter mapping and bounds handling
 */
template<typename ValueType>
class TBaseEvaluator
{
protected:

	/** whether the spline is closed */
	bool bClosedLoop = false;
	
	/** Start point in parent space */
	float ParentStart = 0.0f;
    
	/** End point in parent space */
	float ParentEnd = 1.0f;

	/** How to handle parameters outside the mapped range */
	EOutOfBoundsHandlingMode PreInfinityMode = EOutOfBoundsHandlingMode::Zero;
	EOutOfBoundsHandlingMode PostInfinityMode = EOutOfBoundsHandlingMode::Zero;

public:
	TBaseEvaluator()
	{
	}
	virtual ~TBaseEvaluator() = default;
	
	/**
	 * Serializes evaluator data to/from an archive
	 * @param Ar - Archive to serialize to/from
	 */
	virtual void Serialize(FArchive& Ar)
	{
		Ar << bClosedLoop;

		// Serialize parameter range
		Ar << ParentStart;
		Ar << ParentEnd;

		// Serialize infinity modes
		uint8 PreMode = static_cast<uint8>(PreInfinityMode);
		uint8 PostMode = static_cast<uint8>(PostInfinityMode);
		Ar << PreMode;
		Ar << PostMode;
        
		if (Ar.IsLoading())
		{
			PreInfinityMode = static_cast<EOutOfBoundsHandlingMode>(PreMode);
			PostInfinityMode = static_cast<EOutOfBoundsHandlingMode>(PostMode);
		}
	}
	friend FArchive& operator<<(FArchive& Ar, TBaseEvaluator& Evaluator)
	{
		Evaluator.Serialize(Ar);
		return Ar;	
	}
	
	/** Get the polynomial degree of the evaluator */
	virtual int32 GetDegree() const{ return 1; }

	/** 
	 * Finds interpolation window at the given parameter in channel space
	 * This class implements a default window finding implementation for two-point interpolation
	 * @param Parameter - Parameter value in channel's local space
	 */
	/**  */
	virtual TArray<const ValueType*> FindWindow(
		TArrayView<const TStorageEntry<ValueType>> Entries,
		float Parameter) const
	{
		TArray<const ValueType*> Window;
		if (Entries.Num() < 2) return Window;

		// Map parameter to parent space
		const float ParentParam = MapToParentSpace(Parameter);
		
		// Handle bounds
		if (ParentParam <= Entries[0].Parameter)
		{
			// Before first entry
			Window.Add(&Entries[0].Value);
			Window.Add(&Entries[1].Value);
			return Window;
		}
		else if (ParentParam >= Entries.Last().Parameter)
		{
			// At or beyond last entry
			Window.Add(&Entries[Entries.Num() - 2].Value);
			Window.Add(&Entries.Last().Value);
			return Window;
		}
        
		// Find bracketing points
		int32 Index = 0;
		for (; Index < Entries.Num() - 1; ++Index)
		{
			if (Entries[Index + 1].Parameter > ParentParam)
			{
				break;
			}
		}

		Window.Add(&Entries[Index].Value);
		Window.Add(&Entries[Index + 1].Value);
		return Window;
	}

	/** Default interpolation using the type's interpolation policy */
	virtual ValueType InterpolateWindow(
		TArrayView<const ValueType* const> Window,
		float Parameter) const
	{
		const float MappedParam = MapToParentSpace(Parameter);
		return TSplineInterpolationPolicy<ValueType>::Interpolate(Window, MappedParam);
	}

	/** 
     * Evaluate nth derivative at parameter
     * @param Order - The derivative order (0 = position, 1 = first derivative, etc.)
     * @param Entries - Spline control points
     * @param Parameter - Parameter in normalized space [0,1]
     * @return nth derivative vector
     */
    template<int32 Order>
    ValueType EvaluateDerivative(
        TArrayView<const TStorageEntry<ValueType>> Entries,
        float Parameter) const
    {
        // Order 0 is just regular evaluation
        if constexpr (Order == 0)
        {
            return InterpolateWindow(FindWindow(Entries, Parameter), Parameter);
        }

		TArray<const ValueType*> Window = FindWindow(Entries, Parameter);
		const float MappedParam = MapToParentSpace(Parameter);
		return TDerivativePolicy<ValueType, Order>::Compute(Window, MappedParam);
    }

	/** Clone the evaluator */
	virtual TUniquePtr<TBaseEvaluator> Clone() const
	{
		return MakeUnique<TBaseEvaluator>(*this);
	}
	
	/** Convert from normalized [0,1] to parent space with bounds handling */
	virtual float MapToParentSpace(float NormalizedParam) const
	{
		const float BoundedParam = HandleOutOfBounds(NormalizedParam);
		const float Result = GetParentSpaceMapping(BoundedParam);

		UE_LOG(LogSpline, VeryVerbose, TEXT("MapToParentSpace: %f -> Bounded: %f -> Result: %f"), 
			NormalizedParam, BoundedParam, Result);
		return Result;
	}

	/** Convert from parent space back to normalized [0,1] with bounds handling */
	virtual float MapFromParentSpace(float ParentParam) const
	{
		const float LocalParam = GetNormalizedSpaceMapping(ParentParam);
		const float Result = HandleOutOfBounds(LocalParam);
    
		UE_LOG(LogSpline, VeryVerbose, TEXT("MapFromParentSpace: %f -> Local: %f -> Result: %f"), 
			ParentParam, LocalParam, Result);
		return Result;
	}

	// Virtual function to update parent reference if this is an attribute evaluator
	virtual bool UpdateParentEvaluator(const void* NewParentEvaluator) { return false; }
	
	virtual void SetClosedLoop(bool bInClosedLoop)
	{
		// Only update if state is changing
		if (bClosedLoop != bInClosedLoop)
		{
			bClosedLoop = bInClosedLoop; 
        
			// Update infinity modes for closed loops to ensure proper parameter cycling
			if (bClosedLoop)
			{
				PreInfinityMode = EOutOfBoundsHandlingMode::Cycle;
				PostInfinityMode = EOutOfBoundsHandlingMode::Cycle;
			}
			// Don't revert modes when opening the loop - let user control them explicitly if needed
		}
	}
	bool IsClosedLoop() const { return bClosedLoop; }

	/** Set the mapping range in parent space */
	virtual void SetParentSpaceRange(float InStart, float InEnd)
	{
		ParentStart = InStart;
		ParentEnd = InEnd;
	}

	// Auto-expands parameter range for parameters outside current bounds
	void ExpandRangeToInclude(float Parameter)
	{
		// Expand range if parameter lies outside current bounds
		ParentStart = FMath::Min(ParentStart, Parameter);
		ParentEnd = FMath::Max(ParentEnd, Parameter);
	}

	/** Set Pre-Infinity handling mode when out of bounds*/ 
	void SetPreInfinityMode(EOutOfBoundsHandlingMode InMode)
	{
		PreInfinityMode = InMode;
	}

	/** Set Post-Infinity handling mode when out of bounds */
	void SetPostInfinityMode(EOutOfBoundsHandlingMode InMode)
	{
		PostInfinityMode = InMode;
	}

	/** Get the current post-infinity mode */
	EOutOfBoundsHandlingMode GetPreInfinityMode() const
	{
		return PreInfinityMode;
	}

	/** Get the current post-infinity mode */
	EOutOfBoundsHandlingMode GetPostInfinityMode() const
	{
		return PostInfinityMode;
	}

	/** Get the current parent space range */
	void GetParentSpaceRange(float& OutStart, float& OutEnd) const
	{
		OutStart = ParentStart;
		OutEnd = ParentEnd;
	}

	virtual FArchive& operator<<(FArchive& Ar)
	{
		Ar << ParentStart;
		Ar << ParentEnd;
        
		uint8 PreMode = static_cast<uint8>(PreInfinityMode);
		uint8 PostMode = static_cast<uint8>(PostInfinityMode);
        
		Ar << PreMode;
		Ar << PostMode;
		Ar << bClosedLoop;
        
		if (Ar.IsLoading())
		{
			PreInfinityMode = static_cast<EOutOfBoundsHandlingMode>(PreMode);
			PostInfinityMode = static_cast<EOutOfBoundsHandlingMode>(PostMode);
		}
        
		return Ar;
	}
	
protected:
	/** Override to implement specific parent space mapping */
	virtual float GetParentSpaceMapping(float NormalizedParam) const
	{
		return NormalizedParam;
	}

	/** Override to implement specific normalized space mapping */
	virtual float GetNormalizedSpaceMapping(float ParentParam) const
	{
		return ParentParam;
	}
private:
	/** Apply out-of-bounds handling to parameter */
	float HandleOutOfBounds(float Parameter) const
	{
		if (Parameter < ParentStart)
		{
			switch (PreInfinityMode)
			{
			case EOutOfBoundsHandlingMode::Zero:
				return 0.0f;
			case EOutOfBoundsHandlingMode::Constant:
				return ParentStart;
			case EOutOfBoundsHandlingMode::Cycle:
				{
					const float Range = ParentEnd - ParentStart;
					return FMath::Fmod(Parameter - ParentStart, Range) + ParentStart;
				}
			}
		}
		else if (Parameter > ParentEnd)
		{
			switch (PostInfinityMode)
			{
			case EOutOfBoundsHandlingMode::Zero:
				return 0.0f;
			case EOutOfBoundsHandlingMode::Constant:
				return ParentEnd;
			case EOutOfBoundsHandlingMode::Cycle:
				{
					const float Range = ParentEnd - ParentStart;
					return FMath::Fmod(Parameter - ParentStart, Range) + ParentStart;
				}
			}
		}
		
		return Parameter;
	}
};
} // end namespace UE::Geometry::Spline
} // end namespace UE::Geometry
} // end namespace UE