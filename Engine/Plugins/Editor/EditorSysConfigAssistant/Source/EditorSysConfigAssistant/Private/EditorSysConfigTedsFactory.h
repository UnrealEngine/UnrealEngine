// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Elements/Interfaces/TypedElementDataStorageFactory.h"

#include "EditorSysConfigTedsFactory.generated.h"

/** Registers the data storage table that holds each system config feature's row. */
UCLASS()
class UEditorSysConfigTedsFactory : public UEditorDataStorageFactory
{
	GENERATED_BODY()

public:
	virtual void RegisterTables(UE::Editor::DataStorage::ICoreProvider& DataStorage) override;
};
