// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"
#include "BuiltInAttributeTypes.h"

namespace UE
{
namespace Geometry
{
namespace Spline
{

// Forward declarations
template<typename ValueType> class TAttributeChannel;
class IAttributeChannelBase;

/**
 * Central registry for spline attribute channel types
 */
class FChannelTypeRegistry
{
protected:
	/** Map of registered type names to creation factories */
	static inline TMap<FName, TFunction<TUniquePtr<IAttributeChannelBase>()>> TypeFactories;
    
public:
	/**
	 * Registers a new attribute channel type
	 * @tparam AttributeType The value type of the attribute channel
	 * @param TypeName Unique name for this type
	 */
	template<typename AttributeType>
	static void RegisterType()
	{
		const FName TypeName = TAttributeTypeTraits<AttributeType>::Name;
        
		// Register the creation factory
		TypeFactories.Add(TypeName, []() { 
			return MakeUnique<TAttributeChannel<AttributeType>>();
		});

		// Set the static type name for this channel type
		TAttributeChannel<AttributeType>::SetTypeName(TypeName);
	}

	/**
	 * Unregisters an attribute channel type
	 * @param TypeName The name of the type to unregister
	 */
	static void UnregisterType(const FName& TypeName)
	{
		TypeFactories.Remove(TypeName);
	}
    
	/**
	 * Creates a new channel of the specified type
	 * @param TypeName Type name to create
	 * @return New channel instance, or nullptr if type not found
	 */
	static TUniquePtr<IAttributeChannelBase> CreateChannel(const FName& TypeName)
	{
		if (TFunction<TUniquePtr<IAttributeChannelBase>()>* Factory = TypeFactories.Find(TypeName))
		{
			return (*Factory)();
		}
		return nullptr;
	}
    
	/**
	 * Checks if a type is registered
	 * @param TypeName Type to check
	 * @return True if the type is registered
	 */
	static bool IsTypeRegistered(const FName& TypeName)
	{
		return TypeFactories.Contains(TypeName);
	}
        
    /**
     * Initializes all built-in types
     * Call this during module/library initialization
     */
    static void InitializeBuiltInTypes()
    {
    	// Basic types
    	RegisterType<float>();
    	RegisterType<double>();
    	RegisterType<int32>();
    	RegisterType<bool>();
    
    	// Math types
    	RegisterType<FVector2D>();
    	RegisterType<FVector>();
    	RegisterType<FVector4>();
    	RegisterType<FQuat>();
    	RegisterType<FRotator>();
    	RegisterType<FTransform>();
    
    	// Color types
    	RegisterType<FLinearColor>();
    	RegisterType<FColor>();
    
    	// String types
    	RegisterType<FName>();
    	RegisterType<FString>();
    	RegisterType<FText>();
    }
};

} // namespace Spline
} // namespace Geometry
} // namespace UE