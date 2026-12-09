// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "CoreMinimal.h"
#include "ClassViewerFilterWithReason.h"
#include "DataStorage/Handles.h"

namespace UE::EntityEditor
{
	class FClassAccessValidator;
}

namespace verse
{
	class component;
	class entity;
}

/**
 * A IClassViewerFilter which will filter out the classes which are members of the Components array of an Entity
 */
class FEntityOwnedComponentClassFilter : public IClassViewerFilterWithReason
{
public:

	/**
	 * The constructor which sets the initial pointer to the entity that will be filtered.
	 * This filter will remove any class which is already a member of the Components array
	 * for this Entity. It also removes classes the entity can't reference or construct from InEditingScopeRow.
	 */
	explicit FEntityOwnedComponentClassFilter(const verse::entity* InEntity, FTedsRowHandle InEditingScopeRow);
	/**
	 * The constructor which sets the initial pointer to the entity that will be filtered.
	 * This filter will remove any class which is already a member of the Components array
	 * for this Entity, unless the class is an asset component for a different asset than
	 * ComponentToReplace. It also removes classes the entity can't reference or construct from InEditingScopeRow.
	 */
	explicit FEntityOwnedComponentClassFilter(const verse::component* InComponentToReplace, FTedsRowHandle InEditingScopeRow);

	~FEntityOwnedComponentClassFilter();

	/**
	 * Checks if a class is allowed by this filter.
	 *
	 * @param InClass					The class to be tested.
	 * @param OutOptionalFailureReason	The reason the class is not allowed.
	 */
	bool IsClassAllowed(const UClass* InClass, FText* OutOptionalFailureReason = nullptr);

	/**
	 * Checks if a class is allowed by this filter.
	 *
	 * @param InInitOptions				The Class Viewer/Picker options.
	 * @param InClass					The class to be tested.
	 * @param InFilterFuncs				Useful functions for filtering.
	 * @param OutOptionalFailureReason	The reason the class is not allowed.
	 */
	virtual bool IsClassAllowedWithReason(const FClassViewerInitializationOptions& InInitOptions, const UClass* InClass, TSharedRef<FClassViewerFilterFuncs> InFilterFuncs, FText* OutOptionalFailureReason) override;

	/**
     * Checks if a class is allowed by this filter.
     *
     * @param InInitOptions				The Class Viewer/Picker options.
	 * @param InClass					The class to be tested.
     * @param InFilterFuncs				Useful functions for filtering.
     */
	virtual bool IsClassAllowed(const FClassViewerInitializationOptions& InInitOptions, const UClass* InClass, TSharedRef< class FClassViewerFilterFuncs > InFilterFuncs) override;

	/**
	* Checks if an unloaded class is allowed by this filter.
	*
	* @param InInitOptions				The Class Viewer/Picker options.
	* @param InUnloadedClassData		The information for the unloaded class to be tested.
	* @param InFilterFuncs				Useful functions for filtering.
	*/
	virtual bool IsUnloadedClassAllowed(const FClassViewerInitializationOptions& InInitOptions, 
	                            const TSharedRef< const class IUnloadedBlueprintData > InUnloadedClassData, 
	                            TSharedRef< class FClassViewerFilterFuncs > InFilterFuncs) override;

private:
	/**
	* A pointer to the Entity that will be used to filter out the Components that it already owns,
	* unless the component is an asset component for a different asset than ComponentToReplace
	*/
	TObjectPtr<const verse::entity> Entity;
	TObjectPtr<const verse::component> ComponentToReplace;
	TSharedPtr<const UE::EntityEditor::FClassAccessValidator> AccessValidator;
};

