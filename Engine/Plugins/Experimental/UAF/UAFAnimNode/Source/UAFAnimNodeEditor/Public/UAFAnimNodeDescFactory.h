// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"
#include "StructUtils/InstancedStruct.h"
#include "Templates/SubScriptStructOf.h"
#include "UAF/AnimNodeCore/UAFAnimNode.h"

struct FAssetData;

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

	// The slot that an asset fills, which decides the assets that may fill it. The asset replaces whatever node the
	// slot holds, so the current node is not part of it
	struct FAssetFilterContext
	{
		// False for a slot that gives the node it holds no input pose, such as a FUAFAnimNodeDescEx base. A
		// modifier there would wrap nothing
		bool bAllowModifiers = true;
	};

	// Create a descriptor from the supplied Object for the slot that Context describes. Returns an invalid struct
	// when the Object does not suit that slot, which a caller treats as a refused assignment
	static UAFANIMNODEEDITOR_API TInstancedStruct<FUAFAnimNodeDesc> CreateUAFAnimNodeDataFromObjectForSlot(UObject* Object, const FAssetFilterContext& Context);

	// Create a UAFAnimNodeDesc from the supplied Object.  Existing settings from CurrentDesc will be copied to the new Desc if possible.
	// Returns an invalid struct when the initializer refuses the Object
	static UAFANIMNODEEDITOR_API TInstancedStruct<FUAFAnimNodeDesc> CreateUAFAnimNodeDescFromObjectWithSettings(UObject* Asset, const TInstancedStruct<FUAFAnimNodeDesc>& CurrentDesc);

	// CreateUAFAnimNodeDescFromObjectWithSettings for a slot that may allow no modifier. Returns an invalid struct
	// when the Asset does not suit the slot
	static UAFANIMNODEEDITOR_API TInstancedStruct<FUAFAnimNodeDesc> CreateUAFAnimNodeDescFromObjectForSlot(UObject* Asset, const TInstancedStruct<FUAFAnimNodeDesc>& CurrentDesc, bool bAllowModifiers);

	template<typename TAnimNodeDataType, typename TObjectType>
	using TAnimNodeDataInitializer = TFunction<TAnimNodeDataType(TObjectType*)>;

	// Initializer for an asset class whose descriptor type depends on the asset itself. Returns an invalid struct to
	// refuse an asset that does not suit the slot. Only the loaded asset can tell for certain, because the asset
	// registry data that AssetFilter reads can be out of date
	using FChosenDescInitializer = TFunction<TInstancedStruct<FUAFAnimNodeDesc>(UObject*, const FAssetFilterContext&)>;

	// Whether an asset of a registered class may fill the slot. Reads the asset registry data only, because a
	// picker calls it for every asset that it lists
	using FAssetFilter = TFunction<bool(const FAssetData&, const FAssetFilterContext&)>;

	/**
	 * Registers an asset class whose descriptor type is chosen per asset.
	 *
	 * A Control Rig is the case this exists for: the same asset class becomes a generator descriptor or a
	 * modifier descriptor depending on the events the rig exposes.
	 *
	 * DeclaredDataType is what GetRegisteredObjectClasses filters on, so it must be a base of every
	 * descriptor the initializer can return. The factory ensures on a result outside it, and refuses the asset.
	 * A caller that can return two unrelated descriptors has to declare their common base, which makes the asset
	 * class invisible to a narrower query.
	 *
	 * The factory cannot tell from DeclaredDataType which descriptor an asset makes, so AssetFilter decides
	 * which assets a picker offers for a slot. Without one, the picker applies the fixed type rule to
	 * DeclaredDataType, which refuses no asset unless DeclaredDataType is a modifier.
	 *
	 * Whatever the initializer returns, the factory refuses a modifier for a slot that allows none.
	 *
	 * @return a FTopLevelAssetPath that can be used to unregister the asset type via UnregisterAsset
	 */
	[[nodiscard]] static UAFANIMNODEEDITOR_API FTopLevelAssetPath RegisterAssetWithChosenDesc(
		TSubScriptStructOf<FUAFAnimNodeDesc> DeclaredDataType,
		UClass* ObjectClass,
		FChosenDescInitializer&& Initializer,
		FAssetFilter&& AssetFilter = FAssetFilter());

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

	/**
	 * Whether a picker may offer AssetData for the slot that Context describes.
	 *
	 * False for an asset of an unregistered class, and for an asset whose class is not loaded. A class registered
	 * with a fixed descriptor type that is a modifier is refused where Context allows no modifier. A class
	 * registered with an AssetFilter asks it.
	 */
	[[nodiscard]] static UAFANIMNODEEDITOR_API bool IsAssetAllowed(const FAssetData& AssetData, const FAssetFilterContext& Context);

	// IsAssetAllowed for a loaded Asset. Gathers the asset registry tags only for a class registered with an
	// AssetFilter, because gathering them can be costly and a caller such as a drag hover asks on every mouse move
	[[nodiscard]] static UAFANIMNODEEDITOR_API bool IsAssetAllowed(const UObject* Asset, const FAssetFilterContext& Context);

	// Shows the author a notification that a slot refused Asset. For a caller that acts for the author, once per
	// action: the factory itself shows nothing, because a compile also creates descriptors
	static UAFANIMNODEEDITOR_API void SpawnAssetRefusedNotification(const UObject* Asset);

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
		FInitializerInfo(TSubScriptStructOf<FUAFAnimNodeDesc> InType, FChosenDescInitializer InInitializer)
			: AnimNodeDataType(InType), Initializer(MoveTemp(InInitializer)){}

		FInitializerInfo() = default;

		TSubScriptStructOf<FUAFAnimNodeDesc> AnimNodeDataType;
		FChosenDescInitializer Initializer;

		// Set by RegisterAssetWithChosenDesc only, where it is optional. Null means that IsAssetAllowed applies the
		// fixed type rule to AnimNodeDataType. For a chosen type, the result can still be any type derived from it
		FAssetFilter AssetFilter;
	};

	// The rule that both IsAssetAllowed overloads apply. MakeAssetData runs only for a class with an AssetFilter
	static bool IsAllowedByInitializer(const FInitializerInfo& InitializerInfo, TFunctionRef<FAssetData()> MakeAssetData, const FAssetFilterContext& Context);

	// The fixed type rule: a modifier descriptor needs a slot that allows modifiers
	static bool IsDescTypeAllowed(const UScriptStruct* DescType, const FAssetFilterContext& Context);

	// Register how to create a FUAFAnimNodeDesc from a ObjectClass
	static UAFANIMNODEEDITOR_API FTopLevelAssetPath RegisterAsset(TSubScriptStructOf<FUAFAnimNodeDesc> AnimNodeDataType, UClass* ObjectClass, FAssetInitializer&& Initializer);
	static UAFANIMNODEEDITOR_API const FInitializerInfo* FindAssetInitializer(const UClass* Class);
	static TMap<FTopLevelAssetPath, FInitializerInfo> AssetInitializers;
	static TArray<FTopLevelAssetPath> AllSupportedObjectClassPaths;
};
	
}
