// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"
#include "BoxTypes.h"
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
	
	/** Parameter range in parent space */
	FInterval1f ParentSpaceRange;
    
	/** How to handle parameters outside the mapped range */
	EOutOfBoundsHandlingMode PreInfinityMode = EOutOfBoundsHandlingMode::Zero;
	EOutOfBoundsHandlingMode PostInfinityMode = EOutOfBoundsHandlingMode::Zero;

public:
	TBaseEvaluator():
		ParentSpaceRange(0.0f, 1.0f)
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
		float Min = ParentSpaceRange.Min;
		float Max = ParentSpaceRange.Max;
		Ar << Min;
		Ar << Max;
		
		// Serialize infinity modes
		uint8 PreMode = static_cast<uint8>(PreInfinityMode);
		uint8 PostMode = static_cast<uint8>(PostInfinityMode);
		Ar << PreMode;
		Ar << PostMode;
        
		if (Ar.IsLoading())
		{
			PreInfinityMode = static_cast<EOutOfBoundsHandlingMode>(PreMode);
			PostInfinityMode = static_cast<EOutOfBoundsHandlingMode>(PostMode);
			ParentSpaceRange = FInterval1f(Min, Max);
		}
	}
	friend FArchive& operator<<(FArchive& Ar, TBaseEvaluator& Evaluator)
	{
		Evaluator.Serialize(Ar);
		return Ar;	
	}

	/**
	 * Checks if this evaluator is equal to another evaluator
	 * @param Other - The other evaluator to compare with
	 * @return True if evaluators are considered equal
	 */
	virtual bool IsEqual(const TBaseEvaluator& Other) const
	{
		// Compare essential properties
		if (bClosedLoop != Other.bClosedLoop)
		{
			return false;
		}

		// Compare parameter range
		if (!FMath::IsNearlyEqual(ParentSpaceRange.Min, Other.ParentSpaceRange.Min) ||
			!FMath::IsNearlyEqual(ParentSpaceRange.Max, Other.ParentSpaceRange.Max))
		{
			return false;
		}

		// Compare infinity modes
		if (PreInfinityMode != Other.PreInfinityMode ||
			PostInfinityMode != Other.PostInfinityMode)
		{
			return false;
		}

		// Compare polynomial degree (if derived classes override this)
		if (GetDegree() != Other.GetDegree())
		{
			return false;
		}

		return true;
	}

	/**
     * Equality operator for TBaseEvaluator
     */
    bool operator==(const TBaseEvaluator& Other) const
    {
        return IsEqual(Other);
    }
    
    /**
     * Inequality operator for TBaseEvaluator
     */
    bool operator!=(const TBaseEvaluator& Other) const
    {
        return !IsEqual(Other);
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
	
	/** Convert from child space to parent space with bounds handling */
	virtual float MapToParentSpace(float ChildParam) const
	{
		const float Result = GetParentSpaceMapping(ChildParam);

		UE_LOG(LogSpline, VeryVerbose, TEXT("MapToParentSpace: %f -> Result: %f"), 
			ChildParam, Result);
		return Result;
	}

	/** Convert from parent space back to channel space */
	virtual float MapFromParentSpace(float ParentParam) const
	{
		const float ChildSpaceParam = GetChildSpaceMapping(ParentParam);
		   
		UE_LOG(LogSpline, VeryVerbose, TEXT("MapFromParentSpace: %f -> ChildSpaceParam: %f"), 
			ParentParam, ChildSpaceParam);
		return ChildSpaceParam;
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
	virtual void SetParentSpaceRange(FInterval1f InRange)
	{
		ParentSpaceRange = InRange;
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
	FInterval1f GetParentSpaceRange() const
	{
		return ParentSpaceRange;
	}

	virtual FArchive& operator<<(FArchive& Ar)
	{
		Serialize(Ar);
		return Ar;
	}
	/** Apply out-of-bounds handling to parameter */
	float HandleOutOfBounds(float Parameter) const
	{
		if (Parameter < ParentSpaceRange.Min)
		{
			switch (PreInfinityMode)
			{
			case EOutOfBoundsHandlingMode::Zero:
				return 0.0f;
			case EOutOfBoundsHandlingMode::Constant:
				return ParentSpaceRange.Min;
			case EOutOfBoundsHandlingMode::Cycle:
				{
					const float Range = ParentSpaceRange.Length();
					return FMath::Fmod(Parameter - ParentSpaceRange.Min, Range) + ParentSpaceRange.Min;
				}
			}
		}
		else if (Parameter > ParentSpaceRange.Max)
		{
			switch (PostInfinityMode)
			{
			case EOutOfBoundsHandlingMode::Zero:
				return 0.0f;
			case EOutOfBoundsHandlingMode::Constant:
				return ParentSpaceRange.Max;
			case EOutOfBoundsHandlingMode::Cycle:
				{
					const float Range = ParentSpaceRange.Length();
					return FMath::Fmod(Parameter - ParentSpaceRange.Min, Range) + ParentSpaceRange.Min;
				}
			}
		}
		
		return Parameter;
	}
protected:
	/** Override to implement specific parent space mapping */
	virtual float GetParentSpaceMapping(float ChildSpaceParam) const
	{
		return ChildSpaceParam;
	}

	/** Override to implement specific child space mapping */
	virtual float GetChildSpaceMapping(float ParentParam) const
	{
		return ParentParam;
	}
	
};
} // end namespace UE::Geometry::Spline
} // end namespace UE::Geometry
} // end namespace UE