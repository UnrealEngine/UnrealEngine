// Copyright Epic Games, Inc. All Rights Reserved.

#include "GizmoInteractionCustomization.h"

#include "DetailBuilderTypes.h"
#include "EditorTRSSettings.h"
#include "IDetailChildrenBuilder.h"
#include "IStructureDataProvider.h"

FName FTransformGizmoInteractionCustomization::GetIsolatedPropertyName() const
{
	return GET_MEMBER_NAME_CHECKED(UEditorTRSGizmo, Interaction);
}

FName FTransformGizmoInteractionCustomization::GetIsolatedCategoryName() const
{
	static FLazyName CategoryName(TEXT("Interaction"));
	return CategoryName;
}

const UScriptStruct* FTransformGizmoInteractionCustomization::GetIsolatedStructType() const
{
	static const UScriptStruct* StructType = FTransformGizmoInteraction::StaticStruct();
	return StructType;
}

const void* FTransformGizmoInteractionCustomization::GetDefaultValue() const
{
	return &DefaultInteraction;
}
