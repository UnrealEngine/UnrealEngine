// Copyright Epic Games, Inc. All Rights Reserved.

#include "GizmoDebugCustomization.h"

#include "EditorTRSSettings.h"

FGizmoDebugSettingsCustomization::FGizmoDebugSettingsCustomization()
{
	CVarDebugDraw = MakeShared<TCVarToggle<bool>>(TEXT("Gizmos.DebugDraw"));
	IsPropertyEnabledAttribute = TAttribute<bool>::Create(TAttribute<bool>::FGetter::CreateRaw(this, &FGizmoDebugSettingsCustomization::IsPropertyEnabled));
}

FName FGizmoDebugSettingsCustomization::GetIsolatedPropertyName() const
{
	return GET_MEMBER_NAME_CHECKED(UEditorTRSSettings, Debug);
}

FName FGizmoDebugSettingsCustomization::GetIsolatedCategoryName() const
{
	static FLazyName CategoryName(TEXT("Debug"));
	return CategoryName;
}

const UScriptStruct* FGizmoDebugSettingsCustomization::GetIsolatedStructType() const
{
	static const UScriptStruct* StructType = FGizmoDebugSettings::StaticStruct();
	return StructType;
}

const void* FGizmoDebugSettingsCustomization::GetDefaultValue() const
{
	return &DefaultSettings;
}

bool FGizmoDebugSettingsCustomization::IsPropertyEnabled() const
{
	return CVarDebugDraw.IsValid() && CVarDebugDraw->GetValue();
}
