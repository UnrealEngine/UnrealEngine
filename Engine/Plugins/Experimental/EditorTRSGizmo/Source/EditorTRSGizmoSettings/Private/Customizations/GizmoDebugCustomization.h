// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CVarToggle.h"
#include "EditorGizmos/EditorTRSGizmo.h"
#include "GizmoCustomization.h"
#include "IPropertyTypeCustomization.h"

class FGizmoDebugSettingsCustomization
	: public FTransformGizmoEditorSettingsCustomizationBase
{
public:
	FGizmoDebugSettingsCustomization();

protected:
	virtual FName GetIsolatedPropertyName() const override;
	virtual FName GetIsolatedCategoryName() const override;
	virtual const UScriptStruct* GetIsolatedStructType() const override;
	virtual const void* GetDefaultValue() const override;

private:
	bool IsPropertyEnabled() const;

private:
	FGizmoDebugSettings DefaultSettings;

	TSharedPtr<TCVarToggle<bool>> CVarDebugDraw;
};
