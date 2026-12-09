// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Containers/Map.h"
#include "StructUtils/InstancedStruct.h"
#include "StructUtils/PropertyBag.h"
#include "UObject/NameTypes.h"

#include "CharacterMaterialEditState.generated.h"

#define UE_API CHARACTEREDITSTATE_API

/** Persistent state of the data-driven material-edit tools; stored on the asset. */
USTRUCT()
struct FCharacterMaterialEditState
{
	GENERATED_BODY()

	/**
	 * Per-tool working state keyed by tool name (e.g. "Eyes"). Each entry stores a tool's working struct as an
	 * FInstancedPropertyBag, so its layout and values round-trip without a compiled C++ type.
	 */
	UPROPERTY(VisibleAnywhere, Category = "Material State", meta = (FixedLayout))
	TMap<FName, FInstancedPropertyBag> ToolStates;

	/**
	 * Stores a bag-backed tool's committed working state under InToolName. The state's script struct must be a
	 * runtime-generated UPropertyBag; its descriptors and values are copied into the persisted bag so the edit
	 * round-trips on save/load without a compiled C++ type.
	 * @return False (no-op) when the state is struct-backed rather than bag-backed, leaving the typed path to persist.
	 */
	UE_API bool Set(FName InToolName, const FInstancedStruct& InState);

	/** Finds the persisted bag for InToolName; nullptr when the tool has no saved state. */
	UE_API FInstancedPropertyBag* Find(FName InToolName);
	UE_API const FInstancedPropertyBag* Find(FName InToolName) const;
};

#undef UE_API
