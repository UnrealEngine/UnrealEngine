// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Spline.h"

/**
 * Hermite spline implementation with tangent control
 */
template<typename T, int32 D>
class THermiteSpline : public TSplineBase<T, D>
{
    using Base = TSplineBase<T, D>;
    using FValue = typename Base::FValue;
	
	static const FName TangentInAttribute;
	static const FName TangentOutAttribute;
	
    class FEvaluator : public TBaseEvaluator<FValue>
    {
        const THermiteSpline<T, D>& Owner;

    public:
        explicit FEvaluator(const THermiteSpline<T, D>& InOwner)
            : Owner(InOwner)
        {
        }

        virtual int32 GetDegree() const override { return 3; }

    	virtual TArray<const FValue*> FindWindow(
			TArrayView<const FStorageEntry<FValue>> Entries,
			float Parameter) const override
        {
        	TArray<const FValue*> Window;
        	if (Entries.Num() < 2) return Window;

        	// Map to parent space
        	const float ParentParam = this->MapToParentSpace(Parameter);

        	// Find segment based on clamped parameter
        	const int32 NumSegments = Entries.Num() - 1;
        	
        	// Add explicit clamping for the end points
        	const float ClampedParam = FMath::Clamp(ParentParam, 0.0f, float(NumSegments));
        	const int32 SegmentIndex = FMath::Min(FMath::FloorToInt(ClampedParam), NumSegments - 1);


        	UE_LOG(LogSpline, Verbose, TEXT("FindWindow: t=%f, segment=%d, NumSegments=%d"), 
				ParentParam, SegmentIndex, NumSegments);

        	// Add points that bound this segment
        	Window.Add(&Entries[SegmentIndex].Value);
        	Window.Add(&Entries[SegmentIndex + 1].Value);

        	// Get corresponding tangents
        	static FValue DefaultTanOut, DefaultTanIn;

        	if (SegmentIndex == 0)  // First segment
        	{
        		DefaultTanOut = Entries[1].Value - Entries[0].Value;
        	}
        	else if (SegmentIndex == NumSegments - 1)  // Last segment
        	{
        		DefaultTanOut = (Entries[SegmentIndex + 1].Value - Entries[SegmentIndex].Value) * 0.5f;
        	}
        	else  // Middle segments
        	{
        		DefaultTanOut = (Entries[SegmentIndex + 1].Value - Entries[SegmentIndex - 1].Value) * 0.5f;
        	}

        	if (SegmentIndex == NumSegments - 1)  // Last segment
        	{
        		DefaultTanIn = Entries[NumSegments].Value - Entries[NumSegments - 1].Value;
        	}
        	else if (SegmentIndex == 0)  // First segment
        	{
        		DefaultTanIn = (Entries[SegmentIndex + 2].Value - Entries[SegmentIndex].Value) * 0.5f;
        	}
        	else  // Middle segments
        	{
        		DefaultTanIn = (Entries[SegmentIndex + 2].Value - Entries[SegmentIndex].Value) * 0.5f;
        	}

        	const FValue* TanOut = Owner.GetTangentOut(SegmentIndex);
        	Window.Add(TanOut ? TanOut : &DefaultTanOut);

        	const FValue* TanIn = Owner.GetTangentIn(SegmentIndex + 1);
        	Window.Add(TanIn ? TanIn : &DefaultTanIn);

        	return Window;
        }

        virtual FValue InterpolateWindow(TArrayView<const FValue* const> Window, float Parameter) const override
        {
            if (Window.Num() < 4) return FValue::ZeroVector;

        	// Map to parent space
        	const float ParentParam = this->MapToParentSpace(Parameter);
        	
        	// Parameter is in [0,NumSegments], get local t for segment
        	// Get the segment index and local parameter
        	const int32 NumSegments = Owner.GetNumKeys() - 1;
        	const float SegmentIndex = FMath::Floor(ParentParam);
    
        	// Calculate local T, ensuring we get 1.0 at the end of the last segment
        	float LocalT;
        	if (SegmentIndex >= NumSegments)
        	{
        		LocalT = 1.0f;
        	}
        	else 
        	{
        		LocalT = ParentParam - SegmentIndex;
        	}
        	
        	const float t2 = LocalT * LocalT;
        	const float t3 = t2 * LocalT;

        	// Compute Hermite basis functions with LocalT
        	const float h00 = 2.0f*t3 - 3.0f*t2 + 1.0f;
        	const float h10 = t3 - 2.0f*t2 + LocalT;
        	const float h01 = -2.0f*t3 + 3.0f*t2;
        	const float h11 = t3 - t2;

        	const float Weights[4] = { h00, h01, h10, h11 };
        	return TSplineInterpolationPolicy<FValue>::InterpolateWithBasis(Window, Weights);
        }

    protected:
    	virtual float GetParentSpaceMapping(float NormalizedParam) const override
    	{
    		const int32 NumSegments = Owner.GetNumKeys() - 1;
    		if (NumSegments <= 0) return NormalizedParam;

    		// Map [0,1] to [0, NumSegments]
    		return NormalizedParam * NumSegments;
    	}

    	virtual float GetNormalizedSpaceMapping(float ParentParam) const override
    	{
    		const int32 NumSegments = Owner.GetNumKeys() - 1;
    		if (NumSegments <= 0) return ParentParam;

    		// Map [0, NumSegments] back to [0,1]
    		return ParentParam / NumSegments;
    	}
    };


    FEvaluator* GetEvaluator()
    {
        return static_cast<FEvaluator*>(&this->Values->GetEvaluator());
    }

    const FEvaluator* GetEvaluator() const
    {
        return static_cast<const FEvaluator*>(&this->Values->GetEvaluator());
    }

public:
	THermiteSpline()
		: Base(MakeUnique<FEvaluator>(*this))
	{
		Base::template CreateAttributeChannel<FValue>(TangentInAttribute); 
		Base::template CreateAttributeChannel<FValue>(TangentOutAttribute);
	}
	
    void SetTangentIn(int32 Index, const FValue& Tangent)
    {
		Base::template AddAttributeValue(TangentInAttribute, Tangent, Index);
    }

    void SetTangentOut(int32 Index, const FValue& Tangent)
    {
		Base::template AddAttributeValue(TangentOutAttribute, Tangent, Index);
    }

    const FValue* GetTangentIn(int32 Index) const
    {
		if (const FAttributeChannel<FValue>* Channel = this->template GetAttributeChannel<FValue>(TangentInAttribute))
		{
			return &Channel->GetStorage().GetEntries()[Index].Value;
		}
		return nullptr;
    }

    const FValue* GetTangentOut(int32 Index) const
    {
		if (const FAttributeChannel<FValue>* Channel = this->template GetAttributeChannel<FValue>(TangentOutAttribute))
		{
			return &Channel->GetStorage().GetEntries()[Index].Value;
		}
		return nullptr;
    }

    virtual void Clear() override
    {
        Base::Clear();
    }

protected:
	virtual TSharedPtr<TSplineBase<T, D>> CreateNewInstance() const override
	{
		return MakeShared<THermiteSpline>();
	}
    
	virtual void OnClone(TSharedPtr<TSplineBase<T, D>> NewSpline, ESplineCloneFlags CloneFlags) const override
	{
		TSharedPtr<THermiteSpline> HermiteSpline = StaticCastSharedPtr<THermiteSpline>(NewSpline);
		// if attributes are being cloned, we don't need to explicitly clone the tangents here
		// as they are part of the attributes (already cloned with CopyBaseData call above)
		if (!EnumHasAnyFlags(CloneFlags, ESplineCloneFlags::Attributes))
		{
			// Copy Hermite-specific data
			if (const FAttributeChannel<FValue>* Channel = this->template GetAttributeChannel<FValue>(TangentInAttribute))
			{
				HermiteSpline->AttributeChannels.Add(TangentInAttribute, MakeUnique<FAttributeChannel<FValue>>(*Channel));
			}

			if (const FAttributeChannel<FValue>* Channel = this->template GetAttributeChannel<FValue>(TangentOutAttribute))
			{
				HermiteSpline->AttributeChannels.Add(TangentOutAttribute, MakeUnique<FAttributeChannel<FValue>>(*Channel));
			}
		}
	}
};

template<typename T, int32 D>
const FName THermiteSpline<T, D>::TangentInAttribute = TEXT("TangentIn");

template<typename T, int32 D>
const FName THermiteSpline<T, D>::TangentOutAttribute = TEXT("TangentOut");

// Common type definitions
using FHermiteSpline2f = THermiteSpline<float, 2>;
using FHermiteSpline3f = THermiteSpline<float, 3>;
using FHermiteSpline2d = THermiteSpline<double, 2>;
using FHermiteSpline3d = THermiteSpline<double, 3>;
