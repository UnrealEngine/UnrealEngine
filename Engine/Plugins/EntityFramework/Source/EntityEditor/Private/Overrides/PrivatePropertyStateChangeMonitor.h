// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Elements/Interfaces/TypedElementDataStorageFactory.h"
#include "Elements/Interfaces/TypedElementDataStorageInterface.h"
#include "Templates/SharedPointer.h"

#include "PrivatePropertyStateChangeMonitor.generated.h"

class FPropertyPath;

UCLASS()
class UPropertyStateChangeTedsFactory : public UEditorDataStorageFactory
{
	GENERATED_BODY()

public:
	virtual void RegisterTables(UE::Editor::DataStorage::ICoreProvider& DataStorage) override;
	virtual void RegisterQueries(UE::Editor::DataStorage::ICoreProvider& DataStorage) override;

	UE::Editor::DataStorage::TableHandle GetPropertyWatchTable() const { return PropertyWatchTable; }
	UE::Editor::DataStorage::TableHandle GetObjectWatchTable() const { return ObjectWatchTable; }

private:
	UE::Editor::DataStorage::TableHandle PropertyWatchTable = UE::Editor::DataStorage::InvalidTableHandle;
	UE::Editor::DataStorage::TableHandle ObjectWatchTable = UE::Editor::DataStorage::InvalidTableHandle;
};

USTRUCT()
struct FPropertyState_PropertyPathColumn : public FEditorDataStorageColumn
{
	GENERATED_BODY()
	TSharedPtr<FPropertyPath> Path;
};

USTRUCT()
struct FPropertyState_ObjectColumn : public FEditorDataStorageColumn
{
	GENERATED_BODY()
	TWeakObjectPtr<UObject> Object;
};