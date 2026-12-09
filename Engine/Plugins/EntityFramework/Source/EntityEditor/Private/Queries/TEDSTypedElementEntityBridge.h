// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Elements/Framework/TypedElementHandle.h"
#include "Elements/Interfaces/TypedElementDataStorageInterface.h"
#include "Elements/Interfaces/TypedElementDataStorageFactory.h"
#include "UObject/UObjectGlobals.h"

#include "TEDSTypedElementEntityBridge.generated.h"

/**
 * This class is responsible for acquiring and registering Entity TypedElementHandles
 * with TEDS
 */
UCLASS(Transient)
class UTypedElementEntityBridgeDataStorageFactory : public UEditorDataStorageFactory
{
	GENERATED_BODY()
public:

	virtual void PreRegister(UE::Editor::DataStorage::ICoreProvider& DataStorage) override;
	virtual void RegisterQueries(UE::Editor::DataStorage::ICoreProvider& DataStorage) override;
	virtual void PreShutdown(UE::Editor::DataStorage::ICoreProvider& DataStorage) override;
	
private:
	void RegisterQuery_PopulateTypedElementHandles(UE::Editor::DataStorage::ICoreProvider& DataStorage);
	void HandleBridgeEnabled(bool bEnabled);

	FDelegateHandle BridgeEnableDelegateHandle;
	TArray<UE::Editor::DataStorage::QueryHandle> QueryHandles;

	UE::Editor::DataStorage::QueryHandle GetAllEntitiesQuery = UE::Editor::DataStorage::InvalidQueryHandle;
	UE::Editor::DataStorage::QueryHandle GetAllComponentsQuery = UE::Editor::DataStorage::InvalidQueryHandle;
};
