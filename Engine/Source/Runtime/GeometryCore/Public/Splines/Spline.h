// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "AttributeChannel.h"
#include "BaseEvaluator.h"

namespace UE
{
namespace Geometry
{
namespace Spline
{
/** Flags controlling what data gets copied during spline cloning */
enum class ESplineCloneFlags : uint32
{
	None               = 0,
	CoreData           = 1 << 0,   // Core spline data (points, tangents etc.)
	Attributes		   = 1 << 1,   // Attribute channels

	// Common combinations
	All = CoreData | Attributes,
	CoreOnly = CoreData
};
ENUM_CLASS_FLAGS(ESplineCloneFlags);

// Default evaluator for metadata/attributes that follows parent spline's parameter space
template <typename ValueType, typename SplineT, int32 SplineD>
class TAttributeChannelEvaluator final : public TBaseEvaluator<ValueType>
{
public:
	// Make parent interface type accessible
	using InterfaceType = TBaseEvaluator<ValueType>;

	using SplineValueType = typename TChooseVectorType<SplineT, SplineD>::Type;
	const TBaseEvaluator<SplineValueType>& ParentEvaluator;

public:
	explicit TAttributeChannelEvaluator(const TBaseEvaluator<SplineValueType>& InParentEvaluator)
		: ParentEvaluator(InParentEvaluator)
	{
	}

	virtual TUniquePtr<TBaseEvaluator<ValueType>> Clone() const override
	{
		return MakeUnique<TAttributeChannelEvaluator<ValueType, SplineT, SplineD>>(ParentEvaluator);
	}

	virtual int32 GetDegree() const override
	{
		return ParentEvaluator.GetDegree();
	}

protected:
	virtual float GetParentSpaceMapping(float NormalizedParam) const override
	{
		return ParentEvaluator.MapToParentSpace(NormalizedParam);
	}

	virtual float GetNormalizedSpaceMapping(float ParentParam) const override
	{
		return ParentEvaluator.MapFromParentSpace(ParentParam);
	}

};

/**
 * Base spline class with support for varied attribute channels
 */
template <typename ScalarType, int32 Dimensions, typename EvaluatorType>
class TSplineBase
{
public:
	using ValueType = typename TChooseVectorType<ScalarType, Dimensions>::Type;

protected:
	TAttributeChannel<ValueType> Values;
	TMap<FName, TUniquePtr<IAttributeChannelBase>> AttributeChannels;

public:
	explicit TSplineBase(TUniquePtr<EvaluatorType> InEvaluator = nullptr)
		: Values(InEvaluator ? MoveTemp(InEvaluator) : MakeUnique<EvaluatorType>())
	{
	}

	virtual ~TSplineBase() = default;
	
	TSplineBase(const TSplineBase& Other)
		: Values(Other.Values)
	{
		// Deep copy the attribute channels
		for (const auto& Pair : Other.AttributeChannels)
		{
			AttributeChannels.Add(Pair.Key, Pair.Value->Clone());
		}
	}
    
	TSplineBase& operator=(const TSplineBase& Other)
	{
		if (this != &Other)
		{
			Values = Other.Values;
			AttributeChannels.Empty();
			for (const auto& Pair : Other.AttributeChannels)
			{
				AttributeChannels.Add(Pair.Key, Pair.Value->Clone());
			}
		}
		return *this;
	}

	// Move operations can be defaulted
	TSplineBase(TSplineBase&&) noexcept = default;
	TSplineBase& operator=(TSplineBase&&) noexcept = default;

	friend FArchive& operator<<(FArchive& Ar, TSplineBase& Spline)
	{
		// Serialize main value channel
		Ar << Spline.Values;
        
		// Serialize attribute channels
		int32 NumChannels = Spline.AttributeChannels.Num();
		Ar << NumChannels;
        
		if (Ar.IsSaving())
		{
			for (auto& Pair : Spline.AttributeChannels)
			{
				// Save channel name and data
				Ar << Pair.Key;
				Pair.Value->Serialize(Ar);
			}
		}
		else
		{
			Spline.AttributeChannels.Empty();
            
			for (int32 i = 0; i < NumChannels; ++i)
			{
				FName ChannelName;
				Ar << ChannelName;
                
				// Create new channel
				TUniquePtr<IAttributeChannelBase> Channel = 
					MakeUnique<TAttributeChannel<ValueType>>();
				Channel->Serialize(Ar);
                
				Spline.AttributeChannels.Add(ChannelName, MoveTemp(Channel));
			}
		}
        
		return Ar;
	}

	/**
	  * Creates an attribute channel with a custom evaluator
	  * @tparam AttrType - Custom attribute type
	  * @param Name - Name of the attribute channel
	  * @param AttrEvaluator - Custom evaluator for the attribute channel
	  */
	template <typename AttrType>
	void CreateAttributeChannel( const FName& Name,	TUniquePtr<TBaseEvaluator<AttrType>> AttrEvaluator)
	{
		// Ensure attribute interpolation degree doesn't exceed spline degree
		const int32 SplineDegree = GetEvaluator().GetDegree();
		const int32 AttrDegree = AttrEvaluator->GetDegree();

		if (AttrDegree > SplineDegree)
		{
			// Log an explicit error
			UE_LOG(LogSpline, Error, TEXT("Attribute channel '%s' has a degree (%d) greater than the spline degree (%d). This is not allowed."),
				*Name.ToString(), AttrDegree, SplineDegree);
	
			return;
		}

		TUniquePtr<TAttributeChannel<AttrType>> Channel = MakeUnique<TAttributeChannel<AttrType>>(MoveTemp(AttrEvaluator));
		AttributeChannels.Add(Name, MoveTemp(Channel));
	}

	/**
	 * Creates an attribute channel that follows the spline's evaluation pattern
	 * @tparam AttrType - Custom attribute type
	 * @param Name - Name of the attribute channel 
	 */
	template <typename AttrType>
	void CreateAttributeChannel(const FName& Name)
	{
		using AttributeEvaluator = TAttributeChannelEvaluator<AttrType, ScalarType, Dimensions>;

		// Create the evaluator
		TUniquePtr<AttributeEvaluator> ChannelEvaluator = MakeUnique<AttributeEvaluator>(GetEvaluator());

		// Release ownership and create new unique ptr of base type
		TUniquePtr<TBaseEvaluator<AttrType>> BaseEvaluator(ChannelEvaluator.Release());

		CreateAttributeChannel(Name, MoveTemp(BaseEvaluator));
	}

	/**
	 * Adds a new value to an attribute channel
	 * @tparam AttrType - Custom attribute type
	 * @param Name - Name of the attribute channel
	 * @param Value - Value to add
	 * @param Parameter - Parameter value in parent spline space
	 * @return Index of the added value
	 */
	template <typename AttrType>
	int32 AddAttributeValue(FName Name,	const AttrType& Value, float Parameter)
	{
		if (TAttributeChannel<AttrType>* Channel = GetAttributeChannel<AttrType>(Name))
		{
			return Channel->AddValue(Value, Parameter);
		}
		return INDEX_NONE;
	}

	/**
	 * Adds a new value to the spline's main storage channel.
	 * Also expands the parameter range if necessary.
	 * @param Value - The value to add
	 * @param Parameter - The parameter value in parent spline space
	 * @return 
	 */
	virtual int32 AddValue(const ValueType& Value, float Parameter)
	{
		GetEvaluator().ExpandRangeToInclude(Parameter);
		return Values.AddValue(Value, Parameter);		
	}
	
	/**
	 * Removes value from the spline's main storage channel.
	 * @param Index - Index of the value to remove
	 * @return true if the value was removed
	 */
	virtual bool RemoveValue(int32 Index)
	{
		return Values.RemoveValue(Index);		
	}

	/**
     * Updates an existing value at the specified index
     * @param Index - Index of the value to update
     * @param NewValue - New value to set
     * @return true if the index was valid and value was updated
     */
    virtual bool UpdateValue(int32 Index, const ValueType& NewValue)
    {
        TArray<TStorageEntry<ValueType>>& Entries = Values.GetStorage().GetEntries();
        if (!Entries.IsValidIndex(Index))
        {
            return false;
        }
        
        Entries[Index].Value = NewValue;
        return true;
    }

	/**
	 * Evaluates the spline at the given parameter in parent space
	 * @param Parameter - Parameter value in parent spline space
	 * @return Value at the given parameter
	 */ 
	virtual ValueType Evaluate(float Parameter) const
	{
		return Values.Evaluate(Parameter);
	}

	/**
	 * Evaluates a derivative at the given parameter in parent space
	 * @tparam Order Derivative order
	 * @param Parameter Parameter value in parent spline space
	 * @return Derivative value
	 */
	template<int32 Order>
	ValueType EvaluateDerivative(float Parameter) const
	{
		return GetEvaluator().template EvaluateDerivative<Order>(
			Values.GetStorage().GetEntries(), Parameter);
	}

	/**
	 * Evaluates an attribute derivative at the given parameter in parent space
	 * @tparam AttrType Custom attribute type
	 * @tparam Order Derivative order
	 * @param Name Name of the channel to evaluate
	 * @param Parameter Parameter value in parent spline space
	 * @return Derivative value
	 */
	template<typename AttrType, int32 Order>
	AttrType EvaluateAttributeDerivative(FName Name, float Parameter) const
	{
		if (const TAttributeChannel<AttrType>* Channel = GetAttributeChannel<AttrType>(Name))
		{
			// Convert from parent space to channel's local space
			const float ChannelParam = Channel->GetEvaluator().MapFromParentSpace(Parameter);
			// Evaluate in channel's local space
			return Channel->template EvaluateDerivative<Order>(ChannelParam);
		}
		return AttrType();
	}
	
	/** 
	 * Evaluates an attribute at the given parameter in parent space
	 * @tparam AttrType - Custom attribute type
	 * @param Name - Name of the attribute channel
	 * @param Parameter - Parameter value in parent spline space
	 */
	template <typename AttrType>
	AttrType EvaluateAttribute(FName Name, float Parameter) const
	{
		if (const TAttributeChannel<AttrType>* Channel = GetAttributeChannel<AttrType>(Name))
		{
			// Convert from parent space to channel's local space
			const float ChannelParam = Channel->GetEvaluator().MapFromParentSpace(Parameter);
			// Evaluate in channel's local space
			return Channel->Evaluate(ChannelParam);
		}
		return AttrType();
	}

	/**
	 * Clears all values from the spline including custom attribute channels
	 */
	virtual void Clear()
	{
		Values.Clear();
		for (TTuple<FName, TUniquePtr<IAttributeChannelBase>>& Pair : AttributeChannels)
		{
			static_cast<TAttributeChannel<ValueType>*>(Pair.Value.Get())->Clear();
		}
	}

	/**
	 * Clears all values from a specific attribute channel
	 * @param Name - Name of the attribute channel to clear
	 * @return true if the channel was found and cleared, false otherwise
	 */
	bool ClearAttributeChannel(const FName& Name)
	{
		if (const TUniquePtr<IAttributeChannelBase>* Channel = AttributeChannels.Find(Name))
		{
			(*Channel)->Clear();
			return true;
		}
		return false;
	}

	/** 
	 * Auto-expands parameter range to include all control points.
	 * Called automatically when adding points outside current range.
	 */
	void UpdateParameterRange()
	{
		if (GetNumKeys() < 2) return;

		const auto& Entries = Values.GetStorage().GetEntries();
		const float NewStart = Entries[0].Parameter;
		const float NewEnd = Entries.Last().Parameter;

		SetParameterRange(NewStart, NewEnd);
	}

	/** 
	 * Sets the parameter range for evaluation. This remaps how parameters are interpreted
	 * but does not move control points.
	 * @param InStart - New start parameter
	 * @param InEnd - New end parameter 
	 */
	void SetParameterRange(float InStart, float InEnd)
	{
		GetEvaluator().SetParentSpaceRange(InStart, InEnd);
	}

	/**
	 *  Get custom parameter range in parent space
	 *  @param OutStart - Start of the range
	 *	@param OutEnd - End of the range	
	 */ 
	void GetParameterRange(float& OutStart, float& OutEnd) const
	{
		GetEvaluator().GetParentSpaceRange(OutStart, OutEnd);
	}

	/** Set Pre-Infinity handling mode when out of bounds */ 
	void SetPreInfinityMode(EOutOfBoundsHandlingMode InMode)
	{
		GetEvaluator().SetPreInfinityMode(InMode);
	}

	/** Set Post-Infinity handling mode when out of bounds */
	void SetPostInfinityMode(EOutOfBoundsHandlingMode InMode)
	{
		GetEvaluator().SetPostInfinityMode(InMode);
	}

	/** Get the current post-infinity mode */
	EOutOfBoundsHandlingMode GetPreInfinityMode() const
	{
		return GetEvaluator().GetPreInfinityMode();
	}

	/** Get the current post-infinity mode */
	EOutOfBoundsHandlingMode GetPostInfinityMode() const
	{
		return GetEvaluator().GetPostInfinityMode();
	}

	virtual void SetClosedLoop(bool bInClosedLoop)
	{
		GetEvaluator().SetClosedLoop(bInClosedLoop);
	}
	
	bool IsClosedLoop() const
	{
		return GetEvaluator().IsClosedLoop();
	}

	/** Retrieves the main evaluator from the Values channel */
	EvaluatorType& GetEvaluator()
	{
		return static_cast<EvaluatorType&>(Values.GetEvaluator());
	}

	const EvaluatorType& GetEvaluator() const
	{
		return static_cast<const EvaluatorType&>(Values.GetEvaluator());
	}

	int32 GetNumKeys() const
	{
		return Values.GetStorage().GetEntries().Num();
	}

	ValueType GetValueAt(int32 Index) const
	{
		return Values.GetStorage().GetEntries()[Index].Value;
	}

	float GetParameterAt(int32 Index) const
	{
		return Values.GetStorage().GetEntries()[Index].Parameter;
	}

	/**
	* Creates a clone of this spline, copying all specified data.
	* @param CloneFlags - Flags controlling what data gets copied
	* @return A new spline containing the copied data
	*/
	TSharedPtr<TSplineBase> Clone(ESplineCloneFlags CloneFlags = ESplineCloneFlags::All) const
	{
		TSharedPtr<TSplineBase> NewSpline = CopyBaseData(CloneFlags);
		OnClone(NewSpline, CloneFlags);
		return NewSpline;
	}

protected:
	template <typename AttrType>
	TAttributeChannel<AttrType>* GetAttributeChannel(const FName Name)
	{
		TUniquePtr<IAttributeChannelBase>* Found = AttributeChannels.Find(Name);
		return Found ? static_cast<TAttributeChannel<AttrType>*>(Found->Get()) : nullptr;
	}

	template <typename AttrType>
	const TAttributeChannel<AttrType>* GetAttributeChannel(const FName Name) const
	{
		const TUniquePtr<IAttributeChannelBase>* Found = AttributeChannels.Find(Name);
		return Found ? static_cast<const TAttributeChannel<AttrType>*>(Found->Get()) : nullptr;
	}

	/** Hook for derived classes to copy their specific data after base data is copied */
	virtual void OnClone(TSharedPtr<TSplineBase> NewSpline, ESplineCloneFlags CloneFlags) const {}

	/** 
	 * Get the number of segments in the spline. Derived classes must implement this.
	 * @return Number of segments
	 */
	virtual int32 GetNumSegments() const = 0;
	
	/**
	 * Find nearest point on the spline to a target point
	 * @param Point - Target point
	 * @outparam OutSquaredDistance - Squared distance to the nearest point
	 * @return Parameter value of the nearest point
	 */
	virtual float FindNearest(const ValueType& Point, float& OutSquaredDistance) const = 0;

	/**
	 * Find nearest point on a specific segment
	 * @param Point - Target point
	 * @param SegmentIndex - Index of segment to search
	 * @outparam OutSquaredDistance - Squared distance to the nearest point
	 * @return Parameter value of the nearest point
	 */
	virtual float FindNearestOnSegment(const ValueType& Point, int32 SegmentIndex, float& OutSquaredDistance) const = 0;
private:
	/**
	 * Creates a new instance of the correct derived type for cloning.
	 */
	virtual TSharedPtr<TSplineBase> CreateNewInstance() const = 0;

	/** Creates a new instance and copies common base class state */
	TSharedPtr<TSplineBase> CopyBaseData(ESplineCloneFlags CloneFlags) const
	{
		// Core data is always required for a valid clone
		check(EnumHasAnyFlags(CloneFlags, ESplineCloneFlags::CoreData));

		// Create new instance of correct derived type
		TSharedPtr<TSplineBase> NewSpline = CreateNewInstance();
        NewSpline->Values = Values;

		// Copy parameter range settings
		float Start, End;
		GetParameterRange(Start, End);
		NewSpline->SetParameterRange(Start, End);
	
		// Copy out-of-bounds handling mode
		NewSpline->SetPostInfinityMode(GetPostInfinityMode());
		NewSpline->SetPreInfinityMode(GetPreInfinityMode());

		if (EnumHasAnyFlags(CloneFlags, ESplineCloneFlags::Attributes))
		{
			// Copy all attribute channels
			for (const auto& AttributePair : AttributeChannels)
			{
				const FName& Name = AttributePair.Key;
				const TUniquePtr<IAttributeChannelBase>& Channel = AttributePair.Value;

				// Use type erasure to copy the channel without knowing its concrete type
				if (const TAttributeChannel<ValueType>* TypedChannel = static_cast<const TAttributeChannel<ValueType>*>(Channel.Get()))
				{
					NewSpline->AttributeChannels.Add(Name, MakeUnique<TAttributeChannel<ValueType>>(*TypedChannel));
				}
			}
		}
		return NewSpline;
	}
};


// Common type definitions for convenience and readability
using FSpline2f = TSplineBase<float, 2, TBaseEvaluator<FVector2f>>;
using FSpline3f = TSplineBase<float, 3, TBaseEvaluator<FVector3f>>;
using FSpline2d = TSplineBase<double, 2, TBaseEvaluator<FVector2D>>;
using FSpline3d = TSplineBase<double, 3, TBaseEvaluator<FVector>>;
} // end namespace UE::Geometry::Spline
} // end namespace UE::Geometry
} // end namespace UE