// Copyright Epic Games, Inc. All Rights Reserved.

#include "GizmoStyleCustomization.h"

#include "IDetailChildrenBuilder.h"
#include "IStructureDataProvider.h"

FName FTransformGizmoStyleCustomization::GetIsolatedPropertyName() const
{
	return GET_MEMBER_NAME_CHECKED(UEditorTRSGizmo, Style);
}

FName FTransformGizmoStyleCustomization::GetIsolatedCategoryName() const
{
	static FLazyName CategoryName(TEXT("Style"));
	return CategoryName;
}

const UScriptStruct* FTransformGizmoStyleCustomization::GetIsolatedStructType() const
{
	static const UScriptStruct* StructType = FTransformGizmoStyle::StaticStruct();
	return StructType;
}

const void* FTransformGizmoStyleCustomization::GetDefaultValue() const
{
	return &DefaultStyle;
}
