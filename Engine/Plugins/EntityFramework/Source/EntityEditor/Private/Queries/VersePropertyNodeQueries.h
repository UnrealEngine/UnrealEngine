// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "DataStorage/CommonTypes.h"
#include "Elements/Interfaces/TypedElementDataStorageFactory.h"
#include "UObject/ObjectMacros.h"

#include "VersePropertyNodeQueries.generated.h"

// Tag on property rows whose verse class is an entity.
USTRUCT(meta = (DisplayName = "Verse Entity Property"))
struct FVerseEntityPropertyTag final : public FEditorDataStorageTag
{
	GENERATED_BODY()
};

// Tag on property rows whose verse class is a component that is picked by referencing an existing component in the scene: the component base
// itself, and component subtypes that no Verse asset type derives from. Those that do (e.g. mesh components) keep the Verse asset widgets.
USTRUCT(meta = (DisplayName = "Verse Component Property"))
struct FVerseComponentPropertyTag final : public FEditorDataStorageTag
{
	GENERATED_BODY()
};

// Tag on property rows whose verse class is an interface that no Verse asset type implements. 
// Interfaces that assets implement keep the Verse asset widgets instead.
USTRUCT(meta = (DisplayName = "Verse Interface Property"))
struct FVerseInterfacePropertyTag final : public FEditorDataStorageTag
{
	GENERATED_BODY()
};

// Tag on property rows whose verse class is the origin interface.
USTRUCT(meta = (DisplayName = "Verse Origin Property"))
struct FVerseOriginPropertyTag final : public FEditorDataStorageTag
{
	GENERATED_BODY()
};

// Queries that add Verse-specific data to property editor rows.
UCLASS()
class UVersePropertyNodeQueries : public UEditorDataStorageFactory
{
	GENERATED_BODY()

public:
	~UVersePropertyNodeQueries() override = default;

	virtual void RegisterQueries(UE::Editor::DataStorage::ICoreProvider& DataStorage) override;
};
