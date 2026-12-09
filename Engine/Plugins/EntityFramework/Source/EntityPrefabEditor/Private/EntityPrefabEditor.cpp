// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "EntityPrefabEditor.h"

#include "EntityPrefabToolkit.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(EntityPrefabEditor)

void UEntityPrefabEditor::GetObjectsToEdit(TArray<UObject*>& OutObjectsToEdit)
{
	OutObjectsToEdit.Add(ObjectToEdit);
}

void UEntityPrefabEditor::SetObjectToEdit(UObject* InObject)
{
	ObjectToEdit = InObject;
}

void UEntityPrefabEditor::SetWidgetPurposeNamespace(const FName& InNamespace)
{
	WidgetsPurposeNamespace = InNamespace;
}

TSharedPtr<FBaseAssetToolkit> UEntityPrefabEditor::CreateToolkit()
{
	return MakeShared<FEntityPrefabToolkit>(this, WidgetsPurposeNamespace);
}

#if WITH_AUTOMATION_WORKER
FEntityPrefabToolkit* UEntityPrefabEditor::GetEntityPrefabToolkit() const
{
	return static_cast<FEntityPrefabToolkit*>(ToolkitInstance);
}
#endif

