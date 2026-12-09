// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Containers/Array.h"
#include "Containers/Map.h"
#include "Containers/Set.h"
#include "Containers/UnrealString.h"
#include "DataHierarchyCommonTypes.h"
#include "Delegates/Delegate.h"
#include "Misc/NotNull.h"
#include "Templates/Function.h"
#include "Templates/SharedPointer.h"
#include "Types/ISlateMetaData.h"
#include "UObject/ObjectKey.h"
#include "UObject/WeakObjectPtr.h"
#include "UObject/WeakObjectPtrTemplates.h"

#define UE_API CHARACTEREDITTOOLSEDITOR_API

class FMenuBuilder;
class IDetailChildrenBuilder;
class IDetailGroup;
class IDetailPropertyRow;
class IPropertyHandle;
class IPropertyUtilities;
class SWidget;
class UCharacterMaterialEditConfig;
class UHierarchyCategory;
class UHierarchyElement;
class UPropertyBagHierarchyRoot;

/**
 * Metadata of the view options button (CreateViewOptionsWidget): makes the menu the button opens, so that tests and
 * screenshots can draw it without opening a menu window.
 */
class FCharacterMaterialViewOptionsMenuMetaData : public ISlateMetaData
{
public:
	SLATE_METADATA_TYPE(FCharacterMaterialViewOptionsMenuMetaData, ISlateMetaData)

	explicit FCharacterMaterialViewOptionsMenuMetaData(TFunction<TSharedRef<SWidget>()> InMakeMenu)
		: MakeMenu(MoveTemp(InMakeMenu))
	{
	}

	TFunction<TSharedRef<SWidget>()> MakeMenu;
};

/** Read-only hierarchy presentation shared by material details builders. Preferences belong to this panel only. */
class FCharacterMaterialHierarchyDetails : public TSharedFromThis<FCharacterMaterialHierarchyDetails>
{
public:
	/** Snapshot each mapping's declared source properties once per child rebuild. */
	UE_API void UpdateMappingConfig(TNotNull<const UCharacterMaterialEditConfig*> Config);
	UE_API void ResetMappingConfig();

	/** Count source leaves before UV merging; nested filtering follows the consumer's rendering policy. */
	UE_API void UpdatePropertyCounts(const TArray<TSharedPtr<IPropertyHandle>>& AllProperties,
		const TArray<TSharedPtr<IPropertyHandle>>& VisibleProperties, bool bFilterNestedProperties);

	/** SourcePath is the full runtime dot-path, not a display name or a property-handle wrapper path. */
	UE_API bool IsPropertyUnmapped(FName SourcePath) const;
	UE_API bool ShouldShowProperty(FName SourcePath) const;

	/** Decorates only the name, retaining existing value widgets, tooltips, children, and reset behavior. */
	UE_API void AddUnmappedWarning(IDetailPropertyRow& Row, FName SourcePath, FName AdditionalSourcePath = NAME_None) const;

	/** Order-sensitive layout fingerprint, including root replacement, but excluding property values. */
	UE_API static uint32 CalculateHierarchyHash(const UHierarchyElement* Element);

	/**
	 * Adds hierarchy-ordered rows, followed by unmatched properties. Returns false without adding rows if
	 * Root is unavailable or no displayed handle belongs to a property bag; the caller should use its fallback.
	 * ShouldAddRow optionally suppresses rows before groups are created (for example, a merged UV channel).
	 * It is evaluated once per visible handle. Neither callback is retained.
	 */
	UE_API bool AddRows(IDetailChildrenBuilder& ChildBuilder, const UPropertyBagHierarchyRoot* Root,
		const TArray<TSharedPtr<IPropertyHandle>>& ChildProperties,
		TFunctionRef<void(TSharedPtr<IPropertyHandle>, IDetailGroup*)> AddRow,
		TFunction<bool(TSharedPtr<IPropertyHandle>)> ShouldAddRow = {});

	/**
	 * Returns the same filtered, deduplicated traversal order used by AddRows, including unmatched properties.
	 * Clears OutVisibleProperties and shares AddRows' fallback contract. Use to prepare compound controls
	 * before supplying ShouldAddRow; a fully filtered hierarchy still returns true with an empty array.
	 */
	UE_API bool GetVisibleProperties(const UPropertyBagHierarchyRoot* Root,
		const TArray<TSharedPtr<IPropertyHandle>>& ChildProperties,
		TArray<TSharedPtr<IPropertyHandle>>& OutVisibleProperties) const;

	/**
	 * Requires shared ownership of this helper. Keep captured objects weak; OnChanged should set a dirty
	 * flag and defer child-layout regeneration until Tick, rather than destroying rows during a menu event.
	 * Options are panel-local and do not contribute to CalculateHierarchyHash; OnChanged signals them.
	 * Refresh requests a full view rebuild through PropertyUtilities, recreating the customization.
	 */
	UE_API TSharedRef<SWidget> CreateViewOptionsWidget(
		TFunction<const UPropertyBagHierarchyRoot*()> GetRoot, FSimpleDelegate OnChanged,
		TWeakPtr<IPropertyUtilities> PropertyUtilities);

private:
	struct FRow;

	bool BuildRows(const UPropertyBagHierarchyRoot* Root,
		const TArray<TSharedPtr<IPropertyHandle>>& ChildProperties, TArray<FRow>& OutRows) const;
	bool IsCategoryVisible(TNotNull<const UPropertyBagHierarchyRoot*> Root, const FHierarchyElementIdentity& Identity) const;
	void ToggleCategory(TWeakObjectPtr<const UPropertyBagHierarchyRoot> Root, FHierarchyElementIdentity Identity, FSimpleDelegate OnChanged);
	void BuildCategoryMenu(FMenuBuilder& MenuBuilder, TWeakObjectPtr<const UPropertyBagHierarchyRoot> Root,
		TWeakObjectPtr<const UHierarchyElement> Parent, FSimpleDelegate OnChanged,
		TArray<TWeakObjectPtr<const UHierarchyElement>> Ancestors);
	TSharedRef<SWidget> BuildViewOptionsMenu(const UPropertyBagHierarchyRoot* Root, FSimpleDelegate OnChanged,
		TWeakPtr<IPropertyUtilities> PropertyUtilities);

	int32 VisiblePropertyCount = 0;
	int32 TotalPropertyCount = 0;
	bool bGroupByCategory = true;
	bool bHideUnmappedProperties = false;
	TWeakObjectPtr<const UCharacterMaterialEditConfig> MappingConfig;
	TSet<FName> MappedSourcePaths;

	// Root identity scopes identical category GUIDs in different configs without retaining either asset.
	TMap<FObjectKey, TSet<FHierarchyElementIdentity>> HiddenCategoriesByRoot;
};

#undef UE_API
