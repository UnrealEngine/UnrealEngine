// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "UObject/NameTypes.h"

// Metadata used by StructUtils
namespace UE::StructUtils::Metadata
{
	// Metadata usable in UPROPERTY for customizing the behavior when displaying the property in a property panel or graph node

	/// Common UPROPERTY metadata names.
	extern STRUCTUTILSEDITOR_API const FName HideInDetailPanelsName;
	extern STRUCTUTILSEDITOR_API const FName ShowOnlyInnerPropertiesName;

	/// FInstancedPropertyBag

	/// [PropertyMetadata] FixedLayout: Indicates that the instanced property bag has a fixed layout and it is not possible to add/remove properties.
	extern STRUCTUTILSEDITOR_API const FName FixedLayoutName;

	/// [PropertyMetadata] DefaultType: Default property type when adding a new Property. Should be taken from enum EPropertyBagPropertyType
	extern STRUCTUTILSEDITOR_API const FName DefaultTypeName;

	/// [PropertyMetadata] AllowContainers: By default it is always allowed to create containers (Array, Set) for properties. Use AllowContainers=false to disable container support.
	extern STRUCTUTILSEDITOR_API const FName AllowContainersName;

	UE_DEPRECATED(5.6, "Remains for backwards compatibility. Please see 'AllowContainersName'.")
	extern STRUCTUTILSEDITOR_API const FName AllowArraysName;

	/// [PropertyMetadata] IsPinTypeAccepted: Name of a UFunction with signature bool(FEdGraphPinType). Returns false if the type should be discarded.
	extern STRUCTUTILSEDITOR_API const FName IsPinTypeAcceptedName;

	/// [PropertyMetadata] CanRemoveProperty: Name of a UFunction with signature bool(FGuid, FName). ID and name of the property that will be removed. Returns false if the property should not be removed.
	extern STRUCTUTILSEDITOR_API const FName CanRemovePropertyName;

	/// [PropertyMetadata] ChildRowFeatures: A list of UI features available to the PropertyBag properties when displayed in the details view child rows.
	extern STRUCTUTILSEDITOR_API const FName ChildRowFeaturesName;
}
