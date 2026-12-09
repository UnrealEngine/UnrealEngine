// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "EditorMode/Tools/PCGInteractiveToolSettings.h"

#include "PCGEdModeToolTestSettings.generated.h"

/** Tool settings carrying the base working data, so that the shared tool flow runs on a component without a concrete tool. */
UCLASS(MinimalAPI, NotBlueprintable, Transient, HideDropdown, meta = (Hidden))
class UPCGEdModeToolTestSettings : public UPCGInteractiveToolSettings
{
	GENERATED_BODY()

public:
	inline static const FLazyName ToolTag = "PCGEdModeToolTest";

	virtual FName GetToolTag() const override { return ToolTag; }
	virtual const UScriptStruct* GetWorkingDataType() const override { return FPCGInteractiveToolWorkingData::StaticStruct(); }

	/** The defaults load from this graph instead of the graph registered in the editor preferences. */
	virtual FSoftObjectPath GetDefaultGraph() const override { return FSoftObjectPath(DefaultGraphForTest); }

	TValueOrError<bool, FText> LoadDefaults() { return TryLoadDefaults(); }

	UPROPERTY(Transient)
	TObjectPtr<UPCGGraph> DefaultGraphForTest;
};
