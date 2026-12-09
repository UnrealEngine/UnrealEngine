// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Tools/UAssetEditor.h"
#include "EntityPrefabEditor.generated.h"

class FBaseAssetToolkit;
class FEntityPrefabToolkit;

UCLASS(MinimalAPI, Transient)
class UEntityPrefabEditor : public UAssetEditor
{
	GENERATED_BODY()
public:
	void ENTITYPREFABEDITOR_API SetObjectToEdit(UObject* InObject);

	/**
	 * Selects a namespace variant for the purpose of this editor's widgets in TEDS.
	 * Must be called before Initialize().
	 */
	void ENTITYPREFABEDITOR_API SetWidgetPurposeNamespace(const FName& InNamespace);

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

	FName WidgetsPurposeNamespace = NAME_None;
};

