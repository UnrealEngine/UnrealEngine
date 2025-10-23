// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "EditorGizmos/EditorTRSGizmo.h"
#include "GizmoCustomization.h"
#include "IPropertyTypeCustomization.h"

class FTransformGizmoInteractionCustomization
	: public FTransformGizmoEditorSettingsCustomizationBase
{
protected:
	virtual FName GetIsolatedPropertyName() const override;
	virtual FName GetIsolatedCategoryName() const override;
	virtual const UScriptStruct* GetIsolatedStructType() const override;
	virtual const void* GetDefaultValue() const override;

private:
	FTransformGizmoInteraction DefaultInteraction;
};
