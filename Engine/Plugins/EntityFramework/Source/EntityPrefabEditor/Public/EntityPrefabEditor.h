// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Tools/UAssetEditor.h"
#include "EntityPrefabEditor.generated.h"

class FBaseAssetToolkit;
class FEntityPrefabToolkit;

UCLASS(Transient)
class UEntityPrefabEditor : public UAssetEditor
{
	GENERATED_BODY()
public:
	void SetObjectToEdit(UObject* InObject);

#if WITH_AUTOMATION_WORKER
	/** Returns the toolkit managing this prefab editor. Valid after the editor has been opened. */
	ENTITYPREFABEDITOR_API FEntityPrefabToolkit* GetEntityPrefabToolkit() const;
#endif

protected:
	virtual void GetObjectsToEdit(TArray<UObject*>& OutObjectsToEdit) override;
	virtual TSharedPtr<FBaseAssetToolkit> CreateToolkit() override;

private:
	UPROPERTY(Transient)
	TObjectPtr<UObject> ObjectToEdit;
};

