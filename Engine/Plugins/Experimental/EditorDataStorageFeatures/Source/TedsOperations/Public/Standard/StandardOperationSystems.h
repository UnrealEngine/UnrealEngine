// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "DataStorage/CommonTypes.h"
#include "TaggedOperationSystem.h"

#include "StandardOperationSystems.generated.h"

#define UE_API TEDSOPERATIONS_API

USTRUCT(meta = (DisplayName = "Open Operation"))
struct FOpenOperationTag final : public FEditorDataStorageTag
{
	GENERATED_BODY()
};

USTRUCT(meta = (DisplayName = "Browse Operation"))
struct FBrowseOperationTag final : public FEditorDataStorageTag
{
	GENERATED_BODY()
};

USTRUCT(meta = (DisplayName = "Focus Operation"))
struct FFocusOperationTag final : public FEditorDataStorageTag
{
	GENERATED_BODY()
};

USTRUCT(meta = (DisplayName = "Select Operation"))
struct FSelectOperationTag final : public FEditorDataStorageTag
{
	GENERATED_BODY()
};

namespace UE::Editor::DataStorage::Operations
{
	using FOpenTag = FOpenOperationTag;
	using FBrowseTag = FBrowseOperationTag;
	using FFocusTag = FFocusOperationTag;
	using FSelectTag = FSelectOperationTag;
}

/** Operations that open something in an editor, e.g. an asset in its asset editor. */
UCLASS(MinimalAPI)
class UOpenOperationSystem final : public UTaggedOperationSystem
{
	GENERATED_BODY()

public:
	UE_API virtual const UScriptStruct* GetOperationTag() const override;
};

/** Operations that show something in the browser that holds it, e.g. an asset in the Content Browser. */
UCLASS(MinimalAPI)
class UBrowseOperationSystem final : public UTaggedOperationSystem
{
	GENERATED_BODY()

public:
	UE_API virtual const UScriptStruct* GetOperationTag() const override;
};

/** Operations that frame something in a viewport. */
UCLASS(MinimalAPI)
class UFocusOperationSystem final : public UTaggedOperationSystem
{
	GENERATED_BODY()

public:
	UE_API virtual const UScriptStruct* GetOperationTag() const override;
};

/** Operations that select something in the editor that owns it, replacing the selection. */
UCLASS(MinimalAPI)
class USelectOperationSystem final : public UTaggedOperationSystem
{
	GENERATED_BODY()

public:
	UE_API virtual const UScriptStruct* GetOperationTag() const override;
};

#undef UE_API
