// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"
#include "StructUtils/InstancedStruct.h"
#include "Templates/SubScriptStructOf.h"
#include "UAF/AnimNodeCore/UAFAnimNode.h"

namespace UE::UAF
{
	
struct FUAFAnimNodeDesc;

/*
 * The FUAFAnimNodeDataFactory is used to produce FUAFAnimNodeDesc from UObjects. This is used for UI interactions 
 * in editor when users drop objects on to FUAFAnimNodeDesc slots
 *
 * This factory links UObject class types to FUAFAnimNodeDesc types.
 *
 * Note: It is not a requirement for a FUAFAnimNodeDesc be created from a UObject. It could also be created manually
 * todo: rename to Desc
 */
struct FUAFAnimNodeDataFactory
{
public:

	// Create a UAFAnimNodeData object from the supplied Object (todo: rename to Desc)
	static UAFANIMNODEEDITOR_API TInstancedStruct<FUAFAnimNodeDesc> CreateUAFAnimNodeDataFromObject(UObject* Object);
	
	// Create a UAFAnimNodeDesc from the supplied Object.  Existing settings from CurrentDesc will be copied to the new Desc if possible
	static UAFANIMNODEEDITOR_API TInstancedStruct<FUAFAnimNodeDesc> CreateUAFAnimNodeDescFromObjectWithSettings(UObject* Asset, const TInstancedStruct<FUAFAnimNodeDesc>& CurrentDesc);

	template<typename TAnimNodeDataType, typename TObjectType>
	using TAnimNodeDataInitializer = TFunction<TAnimNodeDataType(TObjectType*)>;

	// Register an UAF asset with the factory
	// This defines a relationship between the TObjectType and the TAnimNodeDataType.
	// The initializer definnes how to create a TAnimNodeDataType from a TObjectType instance
	// @return a FTopLevelAssetPath that can be used to unregister the asset type via UnregisterAsset
	template<typename TAnimNodeDataType, typename TObjectType>
	[[nodiscard]] static FTopLevelAssetPath RegisterAsset(TAnimNodeDataInitializer<TAnimNodeDataType, TObjectType>&& Initializer)
	{
		static_assert(std::is_base_of_v<FUAFAnimNodeDesc, TAnimNodeDataType>); // Check for invalid types. TAnimNodeDataType must derive from FUAFAnimNodeDesc
		return RegisterAsset(TAnimNodeDataType::StaticStruct(), TObjectType::StaticClass(), [Initializer](UObject* ObjectIn)->TInstancedStruct<FUAFAnimNodeDesc>
			{
				return TInstancedStruct<TAnimNodeDataType>::Make(Initializer(Cast<TObjectType>(ObjectIn)));
			});
	}

	// Unregister an UAF asset with the factory
	static UAFANIMNODEEDITOR_API void UnregisterAsset(const FTopLevelAssetPath& InObjectClassPath);

	// Checks if an asset type is registered with the factory
	static UAFANIMNODEEDITOR_API bool IsAssetRegistered(const UClass* AssetClass);

	// Get all registered UClass types
	static UAFANIMNODEEDITOR_API TArray<UClass*> GetRegisteredObjectClasses();

	// Get registered UClass types that correspond to a specific baseclass of FUAFAnimNodeDesc
	static UAFANIMNODEEDITOR_API TArray<UClass*> GetRegisteredObjectClasses(TSubScriptStructOf<FUAFAnimNodeDesc> BaseAssetType);

	template<typename TAnimNodeDataType>
	static TArray<UClass*> GetRegisteredObjectClasses()
	{
		static_assert(std::is_base_of_v<FUAFAnimNodeDesc, TAnimNodeDataType>);
		return GetRegisteredObjectClasses(TAnimNodeDataType::StaticStruct());
	}
private:

	// Untyped UObject initializer
	using FAssetInitializer = TFunction<TInstancedStruct<FUAFAnimNodeDesc>(UObject*)>;

	struct FInitializerInfo
	{
		FInitializerInfo(TSubScriptStructOf<FUAFAnimNodeDesc> Type, FAssetInitializer Initializer)
			: AnimNodeDataType(Type), Initializer(Initializer){}

		FInitializerInfo() = default;
		
		TSubScriptStructOf<FUAFAnimNodeDesc> AnimNodeDataType;
		FAssetInitializer Initializer;
	};
	
	
	// Register how to create a FUAFAnimNodeDesc from a ObjectClass
	static UAFANIMNODEEDITOR_API FTopLevelAssetPath RegisterAsset(TSubScriptStructOf<FUAFAnimNodeDesc> AnimNodeDataType, UClass* ObjectClass, FAssetInitializer&& Initializer);
	static UAFANIMNODEEDITOR_API const FInitializerInfo* FindAssetInitializer(const UClass* Class);
	static TMap<FTopLevelAssetPath, FInitializerInfo> AssetInitializers;
	static TArray<FTopLevelAssetPath> AllSupportedObjectClassPaths;
};
	
}
