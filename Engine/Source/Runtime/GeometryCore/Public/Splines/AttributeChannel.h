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
// Template trait helpers for type validation

/** Compile-time check for Serialize() method */
template<typename T, typename = void>
struct THasSerializeMethod : std::false_type {};

template<typename T>
struct THasSerializeMethod<T, 
	std::void_t<decltype(std::declval<T>().Serialize(std::declval<FArchive&>()))>
> : std::true_type {};

/** Compile-time check for FArchive << operator */
template<typename T, typename = void>
struct THasArchiveOperator : std::false_type {};

template<typename T>
struct THasArchiveOperator<T, 
	std::void_t<decltype(std::declval<FArchive&>() << std::declval<T&>())>
> : std::true_type {};

/** Helper for static_assert that depends on template parameter */
template<typename T>
struct TDependentFalse : std::false_type {};

template<typename T>
struct TAttributeTypeTraits
{
	// Static assert ensures custom types define their name
	static_assert(TDependentFalse<T>::value, 
		"Attribute types must specialize TAttributeTypeTraits<T> with a static 'Name' member.");
};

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
	
	/**
	 * Gets the type name for this channel
	 * @return The registered type name
	 */
	virtual FName GetTypeName() const = 0;

	/**
	 * Updates the parent evaluator reference in the channel
	 * @param NewParentEvaluator - The new parent evaluator to reference
	 * @return True if the parent was updated
	 */
	virtual bool UpdateEvaluatorParent(const void* NewParentEvaluator) { return false; }

	/**
	 * Gets the number of keys in the channel
	 * @return Number of keys
	 */
	virtual int32 NumKeys() const = 0;

	/**
	 * Gets the parameter value at the given index
	 * @param Index - Index of the parameter to retrieve
	 * @return Parameter value
	 */
	virtual float GetParameter(int32 Index) const = 0;

	/**
	 * Sets the parameter value at the given index
	 * @param Index - Index of the parameter to set
	 * @param Param - New parameter value
	 * @return New index of the attribute originally at the given index after any reordering
	 */
	virtual int32 SetParameter(int32 Index, float Param) = 0;

	/**
	 * Removes the value at the given index
	 * @param Index - Index of the value to remove
	 * @return true if the value was removed
	 */
	virtual bool RemoveValue(int32 Index) = 0;

	/**
     * Compare this channel to another channel of the same type
     * @param Other - Channel to compare against
     * @return true if the channels have identical contents
     */
    virtual bool IsEqual(const IAttributeChannelBase& Other) const = 0;

	virtual float MapToParentSpace(float Parameter) const = 0;
	virtual float MapFromParentSpace(float Parameter) const = 0;
};

/**
 * Represents a single attribute channel with its own evaluation scheme
 */
template<typename ValueType>
class TAttributeChannel : public IAttributeChannelBase
{
	/** The registered type name for this channel type */
	static FName TypeName;

	/** Storage for channel values */
	TAttributeStorage<ValueType> Storage;

	/** Evaluator for interpolation */
	TUniquePtr<TBaseEvaluator<ValueType>> Evaluator;

	// Optional overrides:
	TFunction<TArray<const ValueType*>(TArrayView<const TStorageEntry<ValueType>>, float)> FindWindowOverride;
	TFunction<ValueType(TArrayView<const ValueType* const>, float)> InterpolateOverride;

public:
	/** Default constructor */
	TAttributeChannel() 
		: Evaluator(MakeUnique<TBaseEvaluator<ValueType>>())
	{}

	/** Constructor with custom evaluator */
	explicit TAttributeChannel(TUniquePtr<TBaseEvaluator<ValueType>> InEvaluator)
		: Evaluator(MoveTemp(InEvaluator))
	{
	}

	/**
	 * Compare this channel to another channel of the same type
	 * @param Other - Channel to compare against
	 * @return true if the channels have identical contents
	 */
	virtual bool IsEqual(const IAttributeChannelBase& Other) const override
	{
		// First check if the other channel is of the same type
		if (GetTypeName() != Other.GetTypeName())
		{
			return false;
		}

		// Safe to downcast since we checked type name
		const TAttributeChannel<ValueType>* OtherTyped = 
			static_cast<const TAttributeChannel<ValueType>*>(&Other);

		// Compare number of entries
		const TArrayView<const TStorageEntry<ValueType>>& ThisEntries = Storage.GetEntries();
		const TArrayView<const TStorageEntry<ValueType>>& OtherEntries = OtherTyped->Storage.GetEntries();
        
		if (ThisEntries.Num() != OtherEntries.Num())
		{
			return false;
		}

		// Compare each entry's parameter and value
		for (int32 i = 0; i < ThisEntries.Num(); ++i)
		{
			// Use the TStorageEntry equality operator that we defined
			if (!(ThisEntries[i] == OtherEntries[i]))
			{
				return false;
			}
		}

		// Compare evaluator settings
		if (Evaluator && OtherTyped->Evaluator)
		{
			// Compare evaluators using their IsEqual method
			if (!Evaluator->IsEqual(*OtherTyped->Evaluator))
			{
				return false;
			}
		}
		else if (Evaluator != OtherTyped->Evaluator)
		{
			// One has evaluator and the other doesn't
			return false;
		}

		return true;
	}
    
	/**
	 * Equality operator for TAttributeChannel
	 */
	bool operator==(const TAttributeChannel<ValueType>& Other) const
	{
		return IsEqual(Other);
	}
    
	/**
	 * Inequality operator for TAttributeChannel
	 */
	bool operator!=(const TAttributeChannel<ValueType>& Other) const
	{
		return !IsEqual(Other);
	}
	/** 
	 * Implementation of the clone method
	 * Makes a deep copy of this channel 
	 */
	virtual TUniquePtr<IAttributeChannelBase> Clone() const override
	{
		return MakeUnique<TAttributeChannel>(*this);
	}
	
	/** Copy constructor with deep evaluator clone */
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

	/** Copy assignment operator with deep evaluator clone */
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

	/**
	 * Gets the registered type name for this channel
	 */
	virtual FName GetTypeName() const override
	{
		return TypeName;
	}

	/**
	 * Updates the parent evaluator reference in the channel
	 * @param NewParentEvaluator - The new parent evaluator to reference
	 * @return True if the parent was updated
	 */
	virtual bool UpdateEvaluatorParent(const void* NewParentEvaluator) override
	{
		if (Evaluator)
		{
			return Evaluator->UpdateParentEvaluator(NewParentEvaluator);
		}
		return false;
	}
	
	/**
	 * Sets the static type name for this channel type
	 * Called during type registration
	 */
	static void SetTypeName(const FName& InTypeName)
	{
		TypeName = InTypeName;
	}

	friend FArchive& operator<<(FArchive& Ar, TAttributeChannel& Channel)
	{
		Channel.Serialize(Ar);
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
	virtual bool RemoveValue(int32 Index) override
	{
		return Storage.RemoveValue(Index);
	}
	
	/**
	 * Evaluates the channel at the given parameter in channel space
	 * @param Parameter - Parameter value in channel's local space
	 */
	ValueType Evaluate(float Parameter) const
	{
		int32 NumValues = Storage.GetEntries().Num();
		if (NumValues == 0) return ValueType();
		if (NumValues == 1) return Storage.GetEntries()[0].Value;

		Parameter = Evaluator->HandleOutOfBounds(Parameter);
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

	virtual float MapToParentSpace(float Parameter) const override
	{
		return Evaluator->MapToParentSpace(Parameter);
	}

	virtual float MapFromParentSpace(float Parameter) const override
	{
		return Evaluator->MapFromParentSpace(Parameter);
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

		// Add version for future compatibility
		int32 Version = 1;
		Ar << Version;
        
		// If we're still here, serialize our data
		SerializeChannelData(Ar);
    }
	
protected:
    /**
     * Serializes just the internal channel data
     * @param Ar - Archive to serialize to/from
     */
    void SerializeChannelData(FArchive& Ar)
    {
        // Serialize entry count
        int32 NumEntries = Storage.GetEntries().Num();
        Ar << NumEntries;
        
        if (Ar.IsLoading())
        {
            Storage.GetEntries().SetNum(NumEntries);
        }
        
        // Serialize each entry
        for (int32 i = 0; i < NumEntries; ++i)
        {
            // Always serialize the parameter (float)
            Ar << Storage.GetEntries()[i].Parameter;
            
            // Serialize the value using appropriate method
            SerializeValue(Ar, Storage.GetEntries()[i].Value);
        }
        
        // Serialize evaluator
        bool bHasEvaluator = Evaluator != nullptr;
        Ar << bHasEvaluator;
        
        if (bHasEvaluator)
        {
            if (Ar.IsLoading() && !Evaluator)
            {
                Evaluator = MakeUnique<TBaseEvaluator<ValueType>>();
            }
            
            if (Evaluator)
            {
                Ar << *Evaluator;
            }
        }
    }
    
    /**
     * Helper to serialize a value based on its type properties
     * @param Ar - Archive to serialize to/from
     * @param Value - The value to serialize
     */
    void SerializeValue(FArchive& Ar, ValueType& Value)
    {
        // For types with custom Serialize method
        if constexpr (THasSerializeMethod<ValueType>::value)
        {
            Value.Serialize(Ar);
        }
        // For types supporting FArchive << operator
        else if constexpr (THasArchiveOperator<ValueType>::value)
        {
            Ar << Value;
        }
        // For simple POD types
        else if constexpr (TIsPODType<ValueType>::Value)
        {
            Ar << Value;
        }
        // For unsupported types, provide compile-time error
        else
        {
            static_assert(TDependentFalse<ValueType>::value, 
                "Type must support serialization via Serialize() method or operator<< with FArchive");
        }
    }

public:
	virtual int32 NumKeys() const override
	{
		return Storage.GetEntries().Num();
	}

	virtual float GetParameter(int32 Index) const override
	{
		if (Storage.GetEntries().IsValidIndex(Index))
		{
			return Storage.GetEntries()[Index].Parameter;
		}
		return 0.0f;
	}

	virtual int32 SetParameter(int32 Index, float Parameter) override
	{
		if (!Storage.GetEntries().IsValidIndex(Index))
		{
			return INDEX_NONE;
		}

		auto& Entries = Storage.GetEntries();

		Entries[Index].Parameter = Parameter;

		while (Index > 0 && Entries[Index].Parameter < Entries[Index - 1].Parameter)
		{
			Entries.Swap(Index, Index - 1);
			Index--;
		}

		while (Index < Entries.Num() - 1 && Entries[Index].Parameter > Entries[Index + 1].Parameter)
		{
			Entries.Swap(Index, Index + 1);
			Index++;
		}

		return Index;
	}
};
	
	// Initialize static type name for all channel types
	template<typename ValueType>
	FName TAttributeChannel<ValueType>::TypeName = FName(TEXT("Unknown"));
} // end namespace UE::Geometry::Spline
} // end namespace UE::Geometry
} // end namespace UE