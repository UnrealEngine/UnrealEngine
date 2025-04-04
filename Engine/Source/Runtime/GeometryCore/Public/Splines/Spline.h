// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "AttributeChannel.h"
#include "BaseEvaluator.h"
#include "ChannelTypeRegistry.h"
#include "BuiltInAttributeTypes.h"
#include "BoxTypes.h"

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

// Helper function to ensure initialization
inline bool EnsureSplineTypesInitialized()
{
	static std::atomic<bool> bInitialized(false);
	bool bWasInitialized = bInitialized.load(std::memory_order_acquire);

	if (!bWasInitialized)
	{
		if (bInitialized.compare_exchange_strong(bWasInitialized, true))
		{
			UE::Geometry::Spline::FChannelTypeRegistry::InitializeBuiltInTypes();
			return true;
		}
	}

	return bWasInitialized;
}
	
// Default evaluator for metadata/attributes that follows parent spline's parameter space
template <typename ValueType, typename SplineT, int32 SplineD>
class TParentBoundAttributeEvaluator final : public TBaseEvaluator<ValueType>
{
public:
	// Make parent interface type accessible
	using InterfaceType = TBaseEvaluator<ValueType>;

	using SplineValueType = typename TChooseVectorType<SplineT, SplineD>::Type;
	const TBaseEvaluator<SplineValueType>* ParentEvaluator;

public:
	explicit TParentBoundAttributeEvaluator(const TBaseEvaluator<SplineValueType>& InParentEvaluator)
		: ParentEvaluator(&InParentEvaluator)
	{
	}

	virtual TUniquePtr<TBaseEvaluator<ValueType>> Clone() const override
	{
		return MakeUnique<TParentBoundAttributeEvaluator<ValueType, SplineT, SplineD>>(*this);
	}

	virtual int32 GetDegree() const override
	{
		return ParentEvaluator->GetDegree();
	}

	virtual bool UpdateParentEvaluator(const void* NewParentEvaluator) override
	{
		if (NewParentEvaluator)
		{
			using ParentEvalType = TBaseEvaluator<SplineValueType>;
			ParentEvaluator = static_cast<const ParentEvalType*>(NewParentEvaluator);
			return true;
		}
		return false;
	}
protected:
	virtual float MapToParentSpace(float ChildParam) const override
	{
		return ParentEvaluator->MapToParentSpace(ChildParam);
	}

	virtual float MapFromParentSpace(float ParentParam) const override
	{
		return ParentEvaluator->MapFromParentSpace(ParentParam);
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
		// Ensure initialization before creating any attribute channel
		EnsureSplineTypesInitialized();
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
		
		// After loading all channels, update their parent evaluator references
        for (auto& Pair : AttributeChannels)
        {
        	Pair.Value->UpdateEvaluatorParent(&GetEvaluator());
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

			// After loading all channels, update their parent evaluator references
			for (auto& Pair : AttributeChannels)
			{
				Pair.Value->UpdateEvaluatorParent(&GetEvaluator());
			}
		}
		return *this;
	}
	bool operator==(const TSplineBase& Other) const
	{
		// Compare values channel
		if (Values != Other.Values)
		{
			return false;
		}

		// Compare attribute channels
		if (AttributeChannels.Num() != Other.AttributeChannels.Num())
		{
			return false;
		}

		// Check each attribute channel by name and content
		for (const auto& Pair : AttributeChannels)
		{
			const FName& ChannelName = Pair.Key;
			const TUniquePtr<IAttributeChannelBase>& Channel = Pair.Value;

			// Find corresponding channel in Other
			const TUniquePtr<IAttributeChannelBase>* OtherChannelPtr = Other.AttributeChannels.Find(ChannelName);
			if (!OtherChannelPtr || !(*OtherChannelPtr))
			{
				return false;
			}

			// Compare channel contents using the IsEqual method
			const IAttributeChannelBase& OtherChannel = **OtherChannelPtr;
			if (!Channel->IsEqual(OtherChannel))
			{
				return false;
			}
		}

		return true;
	}

	bool operator!=(const TSplineBase& Other) const
	{
		return !(*this == Other);
	}

	// Move operations can be defaulted
	TSplineBase(TSplineBase&&) noexcept = default;
	TSplineBase& operator=(TSplineBase&&) noexcept = default;
	
	friend FArchive& operator<<(FArchive& Ar, TSplineBase& Spline)
	{
		// Ensure initialization before serialization/deserialization
		EnsureSplineTypesInitialized();
		
		// Serialize main value channel
		Ar << Spline.Values;
        
		// Serialize attribute channels
		int32 NumChannels = Spline.AttributeChannels.Num();
		Ar << NumChannels;
        
		if (Ar.IsLoading())
		{
			Spline.AttributeChannels.Empty();
            
			for (int32 i = 0; i < NumChannels; ++i)
			{
				// Read channel name
				FName ChannelName;
				Ar << ChannelName;
            
				// Read the channel type name
				FName ChannelTypeName;
				Ar << ChannelTypeName;
            
				// Create the appropriate channel type using the registry
				TUniquePtr<IAttributeChannelBase> Channel;
            
				if (FChannelTypeRegistry::IsTypeRegistered(ChannelTypeName))
				{
					// Use the registry to create the correct channel type
					Channel = FChannelTypeRegistry::CreateChannel(ChannelTypeName);
				}
				else
				{
					// Default to the spline's value type for unknown types
					Channel = MakeUnique<TAttributeChannel<ValueType>>();
					UE_LOG(LogSpline, Warning, TEXT("Unknown channel type '%s', using default type."), *ChannelTypeName.ToString());
				}
            
				// Deserialize the channel data
				if (Channel)
				{
					Channel->Serialize(Ar);
					Spline.AttributeChannels.Add(ChannelName, MoveTemp(Channel));
				}
			}
			// After loading all channels, update their parent evaluator references
			for (auto& Pair : Spline.AttributeChannels)
			{
				Pair.Value->UpdateEvaluatorParent(&Spline.GetEvaluator());
			}
		}
		else
		{
			for (auto& Pair : Spline.AttributeChannels)
			{
				// Save channel name and data
				Ar << Pair.Key;
				
				// Save type name explicitly - critical for correct deserialization
				FName ChannelTypeName = Pair.Value->GetTypeName();
				Ar << ChannelTypeName;
            
				// Now serialize the channel data
				Pair.Value->Serialize(Ar);
			}
		}
		        
		return Ar;
	}

	/**
	  * Creates an attribute channel with a custom evaluator
	  * @tparam AttrType - Custom attribute type
	  * @param Name - Name of the attribute channel
	  * @param AttrEvaluator - Custom evaluator for the attribute channel
	  * @return true if the channel was created or already exists with matching type, false otherwise
	  */
	template <typename AttrType>
	bool CreateAttributeChannel( const FName& Name,	TUniquePtr<TBaseEvaluator<AttrType>> AttrEvaluator)
	{
		// Check if a channel with this name already exists
		if (const TUniquePtr<IAttributeChannelBase>* ExistingChannel = AttributeChannels.Find(Name))
		{
			// Channel exists - verify it has the same type by comparing type names
			const FName TypeName = TAttributeTypeTraits<AttrType>::Name;
			const FName ExistingTypeName = (*ExistingChannel)->GetTypeName();
        
			if (TypeName != ExistingTypeName)
			{
				// Channel exists but with a different type
				UE_LOG(LogSpline, Warning, TEXT("Failed to create attribute channel '%s': Channel already exists with type '%s', but requested type is '%s'."),
					*Name.ToString(), *ExistingTypeName.ToString(), *TypeName.ToString());
				return false;
			}
        
			// Channel already exists with same type - nothing to do
			return true;
		}

		// Ensure attribute interpolation degree doesn't exceed spline degree
		const int32 SplineDegree = GetEvaluator().GetDegree();
		const int32 AttrDegree = AttrEvaluator->GetDegree();

		if (AttrDegree > SplineDegree)
		{
			// Log an explicit error
			UE_LOG(LogSpline, Error, TEXT("Attribute channel '%s' has a degree (%d) greater than the spline degree (%d). This is not allowed."),
				*Name.ToString(), AttrDegree, SplineDegree);
	
			return false;
		}

		// Ensure the registry itself is initialized
		EnsureSplineTypesInitialized();

		// Ensure this specific type is registered
		const FName TypeName = TAttributeTypeTraits<AttrType>::Name;
		if (!FChannelTypeRegistry::IsTypeRegistered(TypeName))
		{
			FChannelTypeRegistry::RegisterType<AttrType>();
		}

		TUniquePtr<TAttributeChannel<AttrType>> Channel = MakeUnique<TAttributeChannel<AttrType>>(MoveTemp(AttrEvaluator));
		AttributeChannels.Add(Name, MoveTemp(Channel));
		return true;
	}

	/**
	 * Creates an attribute channel that follows the spline's evaluation pattern
	 * @tparam AttrType - Custom attribute type
	 * @param Name - Name of the attribute channel
	 * @return true if the channel was created or already exists with matching type, false otherwise
	 */
	template <typename AttrType>
	bool CreateAttributeChannel(const FName& Name)
	{
		using AttributeEvaluator = TParentBoundAttributeEvaluator<AttrType, ScalarType, Dimensions>;

		// Create the evaluator
		TUniquePtr<AttributeEvaluator> ChannelEvaluator = MakeUnique<AttributeEvaluator>(GetEvaluator());

		// Release ownership and create new unique ptr of base type
		TUniquePtr<TBaseEvaluator<AttrType>> BaseEvaluator(ChannelEvaluator.Release());

		return CreateAttributeChannel(Name, MoveTemp(BaseEvaluator));
	}

	/**
	 * Adds a new value to an attribute channel
	 * @tparam AttrType - Custom attribute type
	 * @param Name - Name of the attribute channel
	 * @param Value - Value to add
	 * @param ParentSpaceParameter - Parameter value in parent spline space
	 * @return Index of the added value
	 */
	template <typename AttrType>
	int32 AddAttributeValue(FName Name,	const AttrType& Value, float ParentSpaceParameter)
	{
		if (TAttributeChannel<AttrType>* Channel = GetAttributeChannel<AttrType>(Name))
		{
			float ChildSpaceParameter = Channel->MapFromParentSpace(ParentSpaceParameter);
			return Channel->AddValue(Value, ChildSpaceParameter);
		}
		return INDEX_NONE;
	}

	/**
	 * Removes a value from an attribute channel
	 * @param Name - Name of the attribute channel
	 * @param Index - Index of the value to remove
	 * @return true if the value was removed
	 */
	bool RemoveAttributeValue(FName Name, int32 Index)
	{
		if (const TUniquePtr<IAttributeChannelBase>* Channel = AttributeChannels.Find(Name))
		{
			return (*Channel)->RemoveValue(Index);
		}
		return false;
	}

	/**
	 * Adds a new value to the spline's main storage channel.
	 * Also expands the parameter range if necessary.
	 * @param Value - The value to add
	 * @param Parameter - The parameter value in parent spline space
     * @return Index of the added value
	 */
	virtual int32 AddValue(const ValueType& Value, float Parameter)
	{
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
	 * @return Value at the given parameter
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
	 * Checks if the spline has an attribute channel with the given name
	 * @param Name - Name of the attribute channel 
	 * @return true if the channel exists, false otherwise
	 */
	bool HasAttributeChannel(const FName& Name) const
	{
		return AttributeChannels.Find(Name) != nullptr;
	}

	/**
	 * Retrieves the number of values in a specific attribute channel
	 * @param Name - Name of the attribute channel
	 * @return Number of values or zero if the channel does not exist
	 */
	int32 NumAttributeValues(const FName& Name) const
	{
		if (const TUniquePtr<IAttributeChannelBase>* Channel = AttributeChannels.Find(Name))
		{
			return (*Channel)->NumKeys();
		}
		return 0;
	}

	/**
	 * Retrieves the parameter value of a specific attribute at the given index
	 * @param Name - Name of the attribute channel
	 * @param Index - Index of the value
	 * @return Parameter value in parent spline space
	 */
	float GetAttributeParameter(const FName& Name, int32 Index) const
	{
		if (const TUniquePtr<IAttributeChannelBase>* Channel = AttributeChannels.Find(Name))
		{
			const float ChannelSpaceParam = (*Channel)->GetParameter(Index);
			return (*Channel)->MapToParentSpace(ChannelSpaceParam);
		}
		return 0.f;
	}

	/**
	 * Updates the parameter of an attribute by index, possibly changing its index to preserve the ordering of the attribute storage
	 * @param Name - Name of the attribute channel
	 * @param Index - Index of the attribute to modify
	 * @param ParentSpaceParameter - Parameter to set in parent spline space
	 * @return New index of the attribute originally at the given index after any reordering
	 */
	int32 SetAttributeParameter(const FName& Name, int32 Index, float ParentSpaceParameter)
	{
		if (const TUniquePtr<IAttributeChannelBase>* Channel = AttributeChannels.Find(Name))
		{
			// Convert from parent space to channel's local space
            const float Parameter = (*Channel)->MapFromParentSpace(ParentSpaceParameter);
			return (*Channel)->SetParameter(Index, Parameter);
		}

		return Index;
	}

	/**
	 * Retrieves the value of a specific attribute at the given index
	 * @tparam AttrType - Custom attribute type
	 * @param Name - Name of the attribute channel
	 * @param Index - Index of the value
	 * @return Attribute value
	 */
	template <typename AttrType>
	AttrType GetAttributeValue(const FName& Name, int32 Index) const
	{
		if (const TAttributeChannel<AttrType>* Channel = GetAttributeChannel<AttrType>(Name))
		{
			if (Channel->GetStorage().GetEntries().IsValidIndex(Index))
			{
				return Channel->GetStorage().GetEntries()[Index].Value;
			}
		}

		return AttrType();
	}

	/**
	 * Sets the value of a specific attribute at the given index
	 * @tparam AttrType - Custom attribute type
	 * @param Name - Name of the attribute channel
	 * @param Index - Index of the value
	 * @param Value - New value to set
	 */
	template <typename AttrType>
	void SetAttributeValue(const FName& Name, int32 Index, const AttrType& Value)
	{
		if (TAttributeChannel<AttrType>* Channel = GetAttributeChannel<AttrType>(Name))
		{
			Channel->GetStorage().GetEntries()[Index].Value = Value;
		}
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
		if (this->IsClosedLoop() != bInClosedLoop)
		{
			this->GetEvaluator().SetClosedLoop(bInClosedLoop);
		}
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

	void SetValueAt(int32 Index, const ValueType& Value)
	{
		Values.GetStorage().GetEntries()[Index].Value = Value;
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

	template <typename AttrType>
	const TAttributeChannel<AttrType>* GetAttributeChannel(const FName& Name) const
	{
		
		// Check if a channel with this name already exists
		if (const TUniquePtr<IAttributeChannelBase>* ExistingChannel = AttributeChannels.Find(Name))
		{
			const FName TypeName = TAttributeTypeTraits<AttrType>::Name;
			const FName ExistingTypeName = (*ExistingChannel)->GetTypeName();
			
			if (TypeName == ExistingTypeName)
			{
				return static_cast<const TAttributeChannel<AttrType>*>(ExistingChannel->Get());
			}
			// Channel exists but with a different type
			UE_LOG(LogSpline, Warning, TEXT("Failed to fetch attribute channel '%s': Channel already exists with type '%s', but requested type is '%s'."),
					*Name.ToString(), *ExistingTypeName.ToString(), *TypeName.ToString());
		}
		return nullptr;
	}
	
	const TAttributeChannel<ValueType>& GetValuesChannel() const
	{
		return Values;
	}
	
	template <typename AttrType>
	TAttributeChannel<AttrType>* GetAttributeChannel(const FName& Name)
	{
		// Check if a channel with this name already exists
		if (TUniquePtr<IAttributeChannelBase>* ExistingChannel = AttributeChannels.Find(Name))
		{
			const FName TypeName = TAttributeTypeTraits<AttrType>::Name;
			const FName ExistingTypeName = (*ExistingChannel)->GetTypeName();
			
			if (TypeName == ExistingTypeName)
			{
				return static_cast<TAttributeChannel<AttrType>*>(ExistingChannel->Get());
			}
			// Channel exists but with a different type
			UE_LOG(LogSpline, Warning, TEXT("Failed to fetch attribute channel '%s': Channel already exists with type '%s', but requested type is '%s'."),
					*Name.ToString(), *ExistingTypeName.ToString(), *TypeName.ToString());
		}
		return nullptr;
	}

	const TMap<FName, TUniquePtr<IAttributeChannelBase>>& GetAttributeChannels() const
	{
		return AttributeChannels;
	}

	template <typename AttrType>
	TArray<FName> GetAttributeChannelNames() const
	{
		TArray<FName> Names;
		const FName TypeName = TAttributeTypeTraits<AttrType>::Name;
    
		for (const auto& Pair : AttributeChannels)
		{
			if (Pair.Value->GetTypeName() == TypeName)
			{
				Names.Add(Pair.Key);
			}
		}
		return Names;
	}
	
	/** 
     * Get the number of segments in the spline. Derived classes must implement this.
     * @return Number of segments
     */
    virtual int32 GetNumSegments() const = 0;

    /**
     * Get splines parameter range
     * @return Parameter range
     */ 
    virtual FInterval1f GetParameterRange() const = 0;
    
    /**
     * Find nearest point on the spline to a target point
     * @param Point - Target point
     * @outparam OutSquaredDistance - Squared distance to the nearest point
     * @return Parameter value of the nearest point in parent space
     */
    virtual float FindNearest(const ValueType& Point, float& OutSquaredDistance) const = 0;

    /**
     * Find nearest point on a specific segment
     * @param Point - Target point
     * @param SegmentIndex - Index of segment to search
     * @outparam OutSquaredDistance - Squared distance to the nearest point
     * @return Parameter value of the nearest point in spline space
     */
    virtual float FindNearestOnSegment(const ValueType& Point, int32 SegmentIndex, float& OutSquaredDistance) const = 0;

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
	
protected:
	TAttributeChannel<ValueType>& GetValuesChannel()
	{
		return Values;
	}
	
	/** Hook for derived classes to copy their specific data after base data is copied */
	virtual void OnClone(TSharedPtr<TSplineBase> NewSpline, ESplineCloneFlags CloneFlags) const {}

	/**
     * Updates value and attribute storage after reparameterization
     * @param OldRange The parameter range before reparameterization
     * @param NewRange The parameter range after reparameterization
     */
    void ReparameterizeStorage(const FInterval1f& OldRange, const FInterval1f& NewRange)
    {
        // Early out if ranges are nearly identical
        if (FMath::IsNearlyEqual(OldRange.Min, NewRange.Min) &&
            FMath::IsNearlyEqual(OldRange.Max, NewRange.Max))
        {
            return;
        }
        
        // 1. Update main value storage
        auto& ValueEntries = Values.GetStorage().GetEntries();
        for (auto& Entry : ValueEntries)
        {
            // Convert parameter to normalized space and back to new range
            float NormalizedParam = OldRange.GetT(Entry.Parameter);
            Entry.Parameter = NewRange.Interpolate(NormalizedParam);
        }
        
        // 2. Update attribute channels
        for (auto& ChannelPair : AttributeChannels)
        {
            IAttributeChannelBase* Channel = ChannelPair.Value.Get();
            
            // Need to store parameters before modifying them as SetParameter can reorder entries
            TArray<TTuple<int32, float>> IndicesAndParams;
            for (int32 i = 0; i < Channel->NumKeys(); ++i)
            {
                float LocalParam = Channel->GetParameter(i);
                float ParentParam = Channel->MapToParentSpace(LocalParam);
                IndicesAndParams.Add(TTuple<int32, float>(i, ParentParam));
            }
            
            // Update each parameter value
            for (const auto& IndexAndParam : IndicesAndParams)
            {
                int32 Index = IndexAndParam.Get<0>();
                float ParentParam = IndexAndParam.Get<1>();
                
                // Remap to new parameter space
                float NormalizedParam = OldRange.GetT(ParentParam);
                float NewParentParam = NewRange.Interpolate(NormalizedParam);
                float NewLocalParam = Channel->MapFromParentSpace(NewParentParam);
                
                // Update parameter
                Channel->SetParameter(Index, NewLocalParam);
            }
            
            // Update parent evaluator reference
            Channel->UpdateEvaluatorParent(&GetEvaluator());
        }
    }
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

				// Clone the channel
				TUniquePtr<IAttributeChannelBase> ClonedChannel = Channel->Clone();
				
				// Update the parent evaluator reference directly
				UpdateChannelEvaluatorParent(ClonedChannel.Get(), NewSpline->GetEvaluator());
				
				// Add to new spline
                NewSpline->AttributeChannels.Add(Name, MoveTemp(ClonedChannel));
			}
		}
		return NewSpline;
	}
	
	/**
	 * Updates the parent evaluator reference in cloned attribute channels
	 */
	void UpdateChannelEvaluatorParent(IAttributeChannelBase* Channel, const EvaluatorType& NewParentEvaluator) const
	{
		if (Channel)
		{
			Channel->UpdateEvaluatorParent(&NewParentEvaluator);
		}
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