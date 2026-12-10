// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Containers/Map.h"
#include "UAF/AnimNodeCore/UAFAnimNodeDesc.h"

#include "UAFLayerStackParameterOverrideTests.generated.h"

struct FUAFAssetInstance;

// A leaf that records the variables owner it is built with, under its tag.
// A layer stack and its layers hold their descs in a TInstancedStruct, so the probe needs a real UScriptStruct.
// UHT reads only header files, so this desc cannot be in the .cpp file.
USTRUCT(meta = (Hidden))
struct FUAFTestLayerStackProbeDesc : public UE::UAF::FUAFAnimNodeDesc
{
	GENERATED_BODY()

	UPROPERTY()
	int32 Tag = 0;

	// Not owned.
	// The map must outlive every node built from this desc.
	// A probe that is built again overwrites its entry.
	TMap<int32, FUAFAssetInstance*>* BuildOwners = nullptr;

	// FUAFAnimNodeDesc impl
	virtual UE::UAF::FUAFAnimNodePtr CreateInstance(UE::UAF::FUAFAnimGraphUpdateContext& Context) const override;
};
