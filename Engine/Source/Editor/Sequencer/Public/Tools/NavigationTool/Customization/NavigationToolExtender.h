// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Tools/NavigationTool/DragDropOps/NavigationToolItemDragDropOp.h"
#include "Tools/NavigationTool/ItemProxies/NavigationToolItemProxyRegistry.h"
#include "Tools/NavigationTool/Providers/NavigationToolProvider.h"

namespace UE::Sequencer::NavigationTool
{

class INavigationTool;
class INavigationToolIconCustomization;

enum class ENavigationToolProvidersChangeType
{
	Add,
	Remove
};

DECLARE_MULTICAST_DELEGATE_ThreeParams(FOnNavigationToolProvidersChanged
	, const TSharedRef<INavigationTool>& /*InTool*/
	, const TSharedRef<FNavigationToolProvider>& /*InProvider*/
	, const ENavigationToolProvidersChangeType /*InChangeType*/);

/** Called when the FNavigationToolItemDragDropOp has been created and Initialized in FNavigationToolItemDragDropOp::Init */
DECLARE_MULTICAST_DELEGATE_OneParam(FOnItemDragDropOpInitialized, FNavigationToolItemDragDropOp&);

/** Singleton class for extending the Sequencer Navigation Tool */
class FNavigationToolExtender
{
public:
	FNavigationToolExtender();
	virtual ~FNavigationToolExtender();

	/**
	 * Retrieves the unique name for the provided Navigation Tool instance.
	 * The Navigation Tool instance name is based on its associated sequencer settings
	 * object name. This provides a unique instance name for each Sequencer type.
	 * @param InTool The Navigation Tool instance for which the name is being retrieved.
	 * @return The name of the Navigation Tool instance if available; otherwise, NAME_None.
	 */
	SEQUENCER_API static FName GetToolInstanceName(const INavigationTool& InTool);

	/**
	 * Registers a Navigation Tool provider for a specified Navigation Tool instance.
	 * This method ensures that the provider is associated with the given tool and replaces any
	 * existing provider with the same identifier, if one exists.
	 * @param InTool The Navigation Tool instance for which the provider will be registered.
	 * @param InProvider The Navigation Tool provider being registered.
	 * @return True if the provider was successfully registered, false otherwise.
	 */
	SEQUENCER_API static bool RegisterToolProvider(const TSharedRef<INavigationTool>& InTool
		, const TSharedRef<FNavigationToolProvider>& InProvider);

	/**
	 * Registers a Navigation Tool provider for a specified Navigation Tool instance.
	 * Unregisters all other providers before registering the given provider.
	 * @param InTool The Navigation Tool instance for which the provider will be registered.
	 * @param InProvider The Navigation Tool provider being registered.
	 * @return True if the provider was successfully registered, false otherwise.
	 */
	SEQUENCER_API static bool RegisterOnlyToolProvider(const TSharedRef<INavigationTool>& InTool
		, const TSharedRef<FNavigationToolProvider>& InProvider);

	/**
	 * Unregisters a Navigation Tool provider associated with a specific instance and identifier.
	 * @param InTool A shared reference to the Navigation Tool from which the provider needs to be unregistered.
	 * @param InProviderId The identifier of the provider to be unregistered.
	 * @return True if the provider was successfully unregistered; false otherwise.
	 */
	SEQUENCER_API static bool UnregisterToolProvider(const TSharedRef<INavigationTool>& InTool, const FName InProviderId);


	/**
	 * Unregisters all Navigation Tool providers associated with a given instance.
	 * @param InTool The Navigation Tool for which all associated providers should be unregistered.
	 */
	SEQUENCER_API static void UnregisterAllToolProviders(const TSharedRef<INavigationTool>& InTool);

	/**
	 * Finds the tool providers associated with the given Navigation Tool instance.
	 * @param InTool The Navigation Tool instance for which to find associated providers.
	 * @param OutProviders A set that will be populated with the found tool providers as weak pointers.
	 * @return True if tool providers were found and populated into OutProviders; otherwise, false.
	 */
	SEQUENCER_API static bool FindToolProviders(const INavigationTool& InTool
		, TSet<TWeakPtr<FNavigationToolProvider>>& OutProviders);

	/**
	 * Iterates over each Navigation Tool provider and executes the predicate function.
	 * The provided predicate function determines whether the iteration continues or stops.
	 * @param InPredicate A function that accepts a reference to an INavigationTool and a shared reference
	 *                    to FNavigationToolProvider. Should return true to continue iteration or false to stop.
	 */
	SEQUENCER_API static void ForEachProvider(const TFunction<bool(INavigationTool& InTool
		, const TSharedRef<FNavigationToolProvider>& InProvider)>& InPredicate);

	/**
	 * Iterates over each Navigation Tool provider and executes the predicate function associated with the given
	 * Navigation Tool instance. The iteration is controlled by the provided predicate function, which determines
	 * whether it continues or stops.
	 * @param InTool The Navigation Tool instance whose providers are to be iterated over.
	 * @param InPredicate A predicate function that takes a shared reference to a Navigation Tool provider as input.
	 *                    The function should return true to continue iteration or false to stop it.
	 */
	SEQUENCER_API static void ForEachToolProvider(INavigationTool& InTool
		, const TFunction<bool(const TSharedRef<FNavigationToolProvider>& InProvider)>& InPredicate);

	/** Event called when a provider has been added or removed from a tool instance. */
	SEQUENCER_API static FOnNavigationToolProvidersChanged& OnProvidersChanged()
	{
		return Get().ProvidersChangedDelegate;
	}

	/** Event called when the FNavigationToolItemDragDropOp has been created and initialized in FNavigationToolItemDragDropOp::Init. */
	SEQUENCER_API static FOnItemDragDropOpInitialized& OnItemDragDropOpInitialized()
	{
		return Get().ItemDragDropOpInitializedDelegate;
	}

	SEQUENCER_API static FNavigationToolItemProxyRegistry& GetItemProxyRegistry()
	{
		return Get().ItemProxyRegistry;
	}

	/**
	 * Get the custom icon for the item if a customization for it exists.
	 * @param InItem The item to find the icon of
	 * @return The custom icon for the item if a customization is found, FSlateIcon() otherwise
	 */
	SEQUENCER_API static FSlateIcon FindOverrideIcon(TSharedPtr<const FNavigationToolItem> InItem);

protected:
	struct FNavigationToolProviderEntry
	{
		FNavigationToolProviderEntry() = delete;
		FNavigationToolProviderEntry(const TSharedRef<INavigationTool>& InTool
			, const TSet<TWeakPtr<FNavigationToolProvider>>& InWeakProviders)
			: WeakTool(InTool)
			, WeakProviders(InWeakProviders)
		{}

		bool operator==(const FNavigationToolProviderEntry& InOther) const
		{
			return (WeakTool.IsValid() && InOther.WeakTool.IsValid())
				&& (WeakTool.Pin() == InOther.WeakTool.Pin());
		}

		friend uint32 GetTypeHash(const FNavigationToolProviderEntry& InEntry)
		{
			return GetTypeHash(InEntry.WeakTool);
		}

		TWeakPtr<INavigationTool> WeakTool;

		TSet<TWeakPtr<FNavigationToolProvider>> WeakProviders;
	};

	static FNavigationToolExtender& Get();

	static FNavigationToolProviderEntry* FindToolProvidersEntry(const INavigationTool& InTool);

	static TSharedPtr<FNavigationToolProvider> FindToolProvider(const INavigationTool& InTool, const FName InProviderId);

	void RegisterOverridenIcon_Internal(const FNavigationToolItemTypeId& InItemTypeId, const TSharedRef<INavigationToolIconCustomization>& InNavigationToolIconCustomization);
	void UnregisterOverriddenIcon_Internal(const FNavigationToolItemTypeId& InItemTypeId, const FName& InSpecializationIdentifier);

	/**
	 * Get the customization for the given item if any.
	 * @param InItem Item to search the customization for.
	 * @return The customization for the item if any; nullptr otherwise.
	 */
	TSharedPtr<INavigationToolIconCustomization> GetCustomizationForItem(const TSharedPtr<const FNavigationToolItem>& InItem) const;

	/** Providers from modules that specify their extensions */
	TSet<FNavigationToolProviderEntry> ToolProviders;

	FOnNavigationToolProvidersChanged ProvidersChangedDelegate;

	FOnItemDragDropOpInitialized ItemDragDropOpInitializedDelegate;

	FNavigationToolItemProxyRegistry ItemProxyRegistry;

	/** Hold the key of the map containing the IconCustomizations */
	struct FIconCustomizationKey
	{
		/** Navigation Tool item class FName (ex. NavigationToolItem) */
		FNavigationToolItemTypeId ItemTypeId = FNavigationToolItemTypeId::Invalid();

		/** Specialization identifier (ex. AvaShapeActor class FName for ActorIcon customization) */
		FName CustomizationSpecializationIdentifier;

		bool operator==(const FIconCustomizationKey& InOther) const
		{
			return ItemTypeId == InOther.ItemTypeId
				&& CustomizationSpecializationIdentifier == InOther.CustomizationSpecializationIdentifier;
		}

		friend uint32 GetTypeHash(FIconCustomizationKey const& InCustomizationKey)
		{
			return HashCombine(GetTypeHash(InCustomizationKey.ItemTypeId)
				, GetTypeHash(InCustomizationKey.CustomizationSpecializationIdentifier));
		}
	};

	TMap<FIconCustomizationKey, TSharedPtr<INavigationToolIconCustomization>> IconRegistry;
};

}
