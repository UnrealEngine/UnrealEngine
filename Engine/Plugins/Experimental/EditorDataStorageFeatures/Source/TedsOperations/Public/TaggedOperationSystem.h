// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "TedsOperationSystem.h"

#include "TaggedOperationSystem.generated.h"

#define UE_API TEDSOPERATIONS_API

class UScriptStruct;

/**
 * Operation system for a purpose that only needs the source row as input. Its operation and input rows carry the tag that
 * the subclass returns from GetOperationTag, so a subclass only names its tag.
 */
UCLASS(MinimalAPI, Abstract)
class UTaggedOperationSystem : public UOperationSystem
{
	GENERATED_BODY()

public:
	UE_API virtual void RegisterTables(UE::Editor::DataStorage::ICoreProvider& Storage) override;

	/** The tag of this system's operation and input rows. Must derive from FEditorDataStorageTag. */
	UE_API virtual const UScriptStruct* GetOperationTag() const;

protected:
	UE_API virtual void GetQueryDescription(UE::Editor::DataStorage::FQueryDescription& OutDescription) const override;
};

#undef UE_API
