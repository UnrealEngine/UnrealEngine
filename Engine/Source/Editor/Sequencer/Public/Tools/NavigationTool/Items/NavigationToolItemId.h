// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Tools/NavigationTool/ItemProxies/INavigationToolItemProxyFactory.h"
#include "UObject/SoftObjectPath.h"

class UMovieSceneSequence;
class UMovieSceneSubSection;
class UObject;

namespace UE::Sequencer::NavigationTool
{

class INavigationToolItem;

/** Struct to identify an item in the Navigation Tool */
struct SEQUENCER_API FNavigationToolItemId
{
	static FNavigationToolItemId RootId;

	static constexpr const TCHAR* Separator = TEXT(",");

	/** Default Ctor. Does not run any CalculateTypeHash so this instance remains invalid */
	FNavigationToolItemId() = default;

	/** More flexible option to just specify the string directly. Could be used for folders (e.g. for a nested folder C could be "A/B/C" */
	FNavigationToolItemId(const FString& InUniqueId);

	/**
	 * Ctor used for Objects that appear ONCE in the Navigation Tool (e.g. an Actor or Component), so only the Object itself is needed for the Id
	 * for objects that can appear multiple times because they're referenced multiple times, see the ctor below that takes in a Referencing Item and Referencing Id
	 * @param InObject the object that the item represents
	 */
	FNavigationToolItemId(const UObject* InObject);

	/**
	 * Ctor used for Objects that are expected to appear multiple times in the Navigation Tool (e.g. a Material Ref)
	 *
	 * Example Id #1:
	 * [Component Path], [Full Path of Material Asset], [Slot Index]
	 * "/Game/World.World:PersistentLevel.StaticMeshActor_0.StaticMeshComponent,/Game/Materials/M_TestMaterial.M_TestMaterial,[Slot 0]"
	 *
	 * Example Id #2:
	 * [Component Path], [Material Instance Dynamic Path], [Slot Index]
	 * "/Game/World.World:PersistentLevel.StaticMeshActor_0.StaticMeshComponent,/Game/World.World:PersistentLevel.StaticMeshActor_0.StaticMeshComponent.MaterialInstanceDynamic_0,[Slot 0]"
	 * 
	 * @param InObject the Object being referenced multiple times (e.g. a Material)
	 * @param InReferencingItem the Item holding a reference to the object (e.g. a Primitive Comp referencing a Material)
	 * @param InReferencingId the Id to differentiate this reference from other references within the same object (e.g. can be slot or property name)
	 */
	FNavigationToolItemId(const UObject* InObject
		, const FNavigationToolItemPtr& InReferencingItem
		, const FString& InReferencingId);

	/**
	 * Ctor used for making the Item Id for a item proxy that will be under the given Parent Item.
	 * Used when the actual Item Proxy is not created yet, but know it's factory and want to know whether the item proxy already exists
	 * @param InParentItem the parent item holding the item proxy
	 * @param InItemProxyFactory the factory responsible of creating the item proxy
	 */
	FNavigationToolItemId(const FNavigationToolItemPtr& InParentItem
		, const INavigationToolItemProxyFactory& InItemProxyFactory);

	/**
	 * Ctor used for making the Item Id for a Item Proxy under the given Parent Item.
	 * @param InParentItem the parent item holding the item proxy
	 * @param InItemProxy the item proxy under the parent item
	 */
	FNavigationToolItemId(const FNavigationToolItemPtr& InParentItem
		, const INavigationToolItem& InItemProxy);

	/**  */
	FNavigationToolItemId(const FNavigationToolItemPtr& InParentItem
		, const UMovieSceneSequence* const InSequence
		, const UMovieSceneSubSection* const InSubSection = nullptr
		, const int32 InSectionIndex = 0);

	FNavigationToolItemId(const FNavigationToolItemId& Other);
	FNavigationToolItemId(FNavigationToolItemId&& Other) noexcept;

	FNavigationToolItemId& operator=(const FNavigationToolItemId& Other);
	FNavigationToolItemId& operator=(FNavigationToolItemId&& Other) noexcept;

	bool operator==(const FNavigationToolItemId& Other) const;

	friend uint32 GetTypeHash(const FNavigationToolItemId& InItemId)
	{
		return InItemId.CachedHash;
	}

	/** Returns whether this Id has a cached hash (i.e. ran any ctor except the default one) */
	bool IsValid() const;

	FString GetStringId() const;

private:
	static FString GetObjectPath(const UObject* const InObject);

	static void AddSeparatedSegment(FString& OutString, const FString& InSegment);

	void CalculateTypeHash();

	FString Id;

	uint32 CachedHash = 0;
	bool bHasCachedHash = false;
};

}
