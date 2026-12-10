// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Containers/Array.h"
#include "Containers/Set.h"
#include "Delegates/Delegate.h"
#include "Framework/Docking/TabManager.h"
#include "Internationalization/Text.h"
#include "Templates/Function.h"
#include "Templates/SharedPointer.h"
#include "Textures/SlateIcon.h"
#include "UObject/NameTypes.h"

#define UE_API TEDSFEATUREORCHESTRATOR_API

class FMenuBuilder;
class SWidget;

namespace UE::Editor::DataStorage::FeatureOrchestrator
{

struct FFeatureSpaceDefinition;

/** Where a Feature Space is kept. */
enum class EFeatureSpaceLocation : uint8
{
	/** Registered by a feature. The user can't change one, only customize it or make spaces from it. */
	BuiltIn,
	/** The user's, in every project. Where saving a built-in keeps its customization. */
	User,
	/** The user's, in this project only. */
	ProjectLocal,
	/** The project's, for everyone working on it: kept in version control. */
	ProjectShared,
};

/** The locations a space can be saved to, in the order a menu lists them. */
inline constexpr EFeatureSpaceLocation SaveLocations[] = { EFeatureSpaceLocation::User, EFeatureSpaceLocation::ProjectLocal, EFeatureSpaceLocation::ProjectShared };

/** The location's name, as the user is shown it. */
UE_API FText GetLocationDisplayName(EFeatureSpaceLocation Location);
UE_API FText GetLocationTooltip(EFeatureSpaceLocation Location);

/** A space, as a space picker names it: one location can only keep one space with an ID. */
struct FFeatureSpaceRef
{
	FName SpaceId;
	EFeatureSpaceLocation Location = EFeatureSpaceLocation::BuiltIn;

	bool IsSet() const { return !SpaceId.IsNone(); }
	bool operator==(const FFeatureSpaceRef& Other) const { return SpaceId == Other.SpaceId && Location == Other.Location; }
	friend uint32 GetTypeHash(const FFeatureSpaceRef& Ref) { return HashCombine(GetTypeHash(Ref.SpaceId), static_cast<uint32>(Ref.Location)); }
};

/**
 * The data-based definition of a Feature Space.
 */
struct FFeatureSpaceDefinition
{
	/** Unique within its location. Registering an ID again at the same location replaces the previous definition. */
	FName SpaceId;
	FText DisplayName;
	FText ToolTip;
	FSlateIcon Icon;
	/**
	 * Which space the orchestrator starts in: the available built-in with the highest priority, the first registered among
	 * equals, or its customization in its place. Other spaces only start when no built-in is available.
	 */
	int32 Priority = 0;
	/**
	 * The arrangement of the tabs, as any tab manager layout: areas, floating windows, nested splitters and sidebars.
	 * Every tab it opens (OpenedTab, or SidebarTab) is required for the space to be available, unless it is optional or
	 * contextual. Tabs that aren't available when it is applied keep their place, closed, and take it when they are.
	 */
	TSharedPtr<FTabManager::FLayout> Layout;
	/** Tabs the layout opens that the space is available without. */
	TSet<FName> OptionalTabs;
	/**
	 * Tabs placed for when they are relevant: closed when the space is applied, whatever the layout says, and never
	 * required. The feature that registers one opens it in ShowContextually.
	 */
	TSet<FName> ContextualTabs;
	EFeatureSpaceLocation Location = EFeatureSpaceLocation::BuiltIn;
	/** The ID of the space this one was saved as from, or None. A customization's is its built-in's. */
	FName BasedOn;
	/**
	 * Whether saving this built-in keeps a customization of it. Clear it for a built-in a customization couldn't stand for,
	 * such as one made for a single target: it can still be saved as a space of its own. Only read for built-ins.
	 */
	bool bCanCustomize = true;

	FFeatureSpaceRef GetRef() const { return FFeatureSpaceRef{ .SpaceId = SpaceId, .Location = Location }; }
};

/** Saves and removes user spaces, and optionally reads them back. */
class IFeatureSpaceStore
{
public:
	virtual ~IFeatureSpaceStore() = default;

	/** Keep the space at its location, replacing the one with its ID there. @returns the problems, empty when kept. */
	virtual FString WriteSpace(const FFeatureSpaceDefinition& Space) = 0;

	/** Delete the space with the ID at the location. @returns the problems, empty when deleted or when there was none. */
	virtual FString RemoveSpace(FName SpaceId, EFeatureSpaceLocation Location) = 0;

	/** The spaces it holds. Empty for a store that doesn't read back. */
	virtual TArray<FFeatureSpaceDefinition> ReadSpaces() const { return {}; }

	/** Broadcast synchronously when its spaces change. Null for a store that doesn't report changes. */
	virtual FSimpleMulticastDelegate* OnSpacesChanged() { return nullptr; }
};

/** The name of the orchestrator's Window menu. */
inline const FName WindowMenuName("Window");

}

#undef UE_API
