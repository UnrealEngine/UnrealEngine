// Copyright Epic Games, Inc. All Rights Reserved.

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

TSharedPtr<FBaseAssetToolkit> UEntityPrefabEditor::CreateToolkit()
{
	return MakeShared<FEntityPrefabToolkit>(this);
}

#if WITH_AUTOMATION_WORKER
FEntityPrefabToolkit* UEntityPrefabEditor::GetEntityPrefabToolkit() const
{
	return static_cast<FEntityPrefabToolkit*>(ToolkitInstance);
}
#endif

