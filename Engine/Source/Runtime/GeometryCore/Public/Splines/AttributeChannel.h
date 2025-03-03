// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "ParameterizedStorage.h"
#include "BaseEvaluator.h"
namespace UE
{
namespace Geometry
{
namespace Spline
{
/** Base interface for attribute channels **/
class IAttributeChannelBase
{
public:
	virtual ~IAttributeChannelBase() = default;

	/** Clears all values from this channel */
    virtual void Clear() = 0;

	/** 
	 * Creates a deep copy of this channel
	 * @return A new instance of the channel
	 */
	virtual TUniquePtr<IAttributeChannelBase> Clone() const = 0;

	
	/**
	 * Serializes the channel to/from an archive
	 * @param Ar - Archive to serialize to/from
	 */
	virtual void Serialize(FArchive& Ar) {};
};

/**
 * Represents a single attribute channel with its own evaluation scheme
 */
template<typename ValueType>
class TAttributeChannel : public IAttributeChannelBase
{
    TAttributeStorage<ValueType> Storage;
    TUniquePtr<TBaseEvaluator<ValueType>> Evaluator;

    // Optional overrides:
    TFunction<TArray<const ValueType*>(TArrayView<const TStorageEntry<ValueType>>, float)> FindWindowOverride;
    TFunction<ValueType(TArrayView<const ValueType* const>, float)> InterpolateOverride;

public:
	TAttributeChannel() 
		: Evaluator(MakeUnique<TBaseEvaluator<ValueType>>())
	{}
	
    explicit TAttributeChannel(TUniquePtr<TBaseEvaluator<ValueType>> InEvaluator)
        : Evaluator(MoveTemp(InEvaluator))
    {
    }

	// Make copying logic live in the channel class
	virtual TUniquePtr<IAttributeChannelBase> Clone() const override
	{
    	return MakeUnique<TAttributeChannel>(*this);
    }
	
	// Add copy constructor to properly clone the evaluator
	TAttributeChannel(const TAttributeChannel& Other)
		: Storage(Other.Storage)
		, FindWindowOverride(Other.FindWindowOverride)
		, InterpolateOverride(Other.InterpolateOverride)
    {
    	if (Other.Evaluator)
    	{
    		Evaluator = Other.Evaluator->Clone();
    	}
    }

	// Add copy assignment
	TAttributeChannel& operator=(const TAttributeChannel& Other)
    {
    	if (this != &Other)
    	{
    		Storage = Other.Storage;
    		FindWindowOverride = Other.FindWindowOverride;
    		InterpolateOverride = Other.InterpolateOverride;

    		if (Other.Evaluator)
    		{
    			Evaluator = Other.Evaluator->Clone();
    		}
    		else
    		{
    			Evaluator.Reset();
    		}
    	}
    	return *this;
    }

    friend FArchive& operator<<(FArchive& Ar, TAttributeChannel& Channel)
    {
    	// Serialize storage
    	Ar << Channel.Storage;
        
    	// Handle evaluator serialization
    	bool bHasEvaluator = Channel.Evaluator != nullptr;
    	Ar << bHasEvaluator;
        
    	if (Ar.IsSaving())
    	{
    		if (bHasEvaluator)
    		{
    			Ar << *Channel.Evaluator;
    		}
    	}
    	else
    	{
    		if (bHasEvaluator)
    		{
    			// Create appropriate evaluator type and serialize
    			if (!Channel.Evaluator)
    			{
    				Channel.Evaluator = MakeUnique<TBaseEvaluator<ValueType>>();
    			}
    			Ar << *Channel.Evaluator;
    		}
    	}
        
    	return Ar;
    }

	/**
	 * Clears all values from this channel
	 */
	virtual void Clear() override
	{
		Storage.Clear();
	}
	
    /**
     * Adds a new value to the channel at the given parameter
     * @param Value 
     * @param Parameter
     * @return Index of the added value
     */
    int32 AddValue(const ValueType& Value, float Parameter)
    {
        return Storage.AddValue(Value, Parameter);
    }

	/**
	 * Removes a value from the channel at the given index
	 * @param Index - Index of the value to remove
	 * @return True if the value was removed
	 */
	bool RemoveValue(int32 Index)
	{
		return Storage.RemoveValue(Index);
	}
	
    /**
     * Evaluates the channel at the given parameter in channel space
     * @param Parameter - Parameter value in channel's local space
     */
    ValueType Evaluate(float Parameter) const
    {
        if (Storage.GetEntries().Num() == 0) return ValueType();
        if (Storage.GetEntries().Num() == 1) return Storage.GetEntries()[0].Value;

        // Get window using override or evaluator
        TArray<const ValueType*> Window;
        if (FindWindowOverride)
        {
            Window = FindWindowOverride(Storage.GetEntries(), Parameter);
        }
        else
        {
            Window = Evaluator->FindWindow(Storage.GetEntries(), Parameter);
        }
        if (Window.Num() == 0) return ValueType();
        
        if (InterpolateOverride)
        {
            return InterpolateOverride(Window, Parameter);
        }
        return Evaluator->InterpolateWindow(Window, Parameter);
    }

	// Evaluate nth derivative of attribute
	template<int32 Order>
	ValueType EvaluateDerivative(float Parameter) const
    {
    	if (Storage.GetEntries().Num() == 0) return ValueType();
        
    	// Use policy for derivative calculation
    	auto Window = Evaluator->FindWindow(Storage.GetEntries(), Parameter);

    	// Get parameter range from evaluator
    	float Start, End;
    	Evaluator->GetParentSpaceRange(Start, End);
    	const float ParamScale = End - Start;
        
    	if (FMath::IsNearlyZero(ParamScale))
    	{
    		return ValueType();
    	}
        
    	return TSplineInterpolationPolicy<ValueType>::CalculateDerivative<Order>(
			Window, Parameter, 1.0f / ParamScale);
    }

    TBaseEvaluator<ValueType>& GetEvaluator()
    {
        return *Evaluator;
    }
    
    const TBaseEvaluator<ValueType>& GetEvaluator() const
    {
        return *Evaluator;
    }
    
    // Access to underlying storage
	TAttributeStorage<ValueType>& GetStorage() 
    {
        return Storage;
    }
    
    const TAttributeStorage<ValueType>& GetStorage() const
    {
        return Storage;
    }
    

    // Set overrides
    void SetFindWindowOverride(TFunction<TArray<const ValueType*>(TArrayView<const TStorageEntry<ValueType>>, float)> Override)
    {
        FindWindowOverride = MoveTemp(Override);
    }

    void SetInterpolateOverride(TFunction<ValueType(TArrayView<const ValueType* const>, float)> Override)
    {
        InterpolateOverride = MoveTemp(Override);
    }
    
    // Clear overrides
    void ClearOverrides()
    {
        FindWindowOverride = nullptr;
        InterpolateOverride = nullptr;
    }

    virtual void Serialize(FArchive& Ar) override
    {
		IAttributeChannelBase::Serialize(Ar);
		
		Ar << *this;
    }
};

} // end namespace UE::Geometry::Spline
} // end namespace UE::Geometry
} // end namespace UE