// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Engine/DataTable.h"
#include "K2Node.h"
#include "UObject/ObjectPtr.h"

#include "GameplayCamerasEditorTestObjects.generated.h"

class UCameraRigAsset;

/**
 * Data table row that references a camera rig, for testing rigs picked from data tables.
 */
USTRUCT()
struct FCameraRigTestTableRow : public FTableRowBase
{
	GENERATED_BODY()

	UPROPERTY()
	TObjectPtr<UCameraRigAsset> CameraRig;
};

/**
 * Blueprint node that records how it gets serialized. A saving reference collector makes UK2Node fix up
 * its pin string data, which can find objects, and finding objects is fatal while a package is being saved.
 */
UCLASS(Hidden)
class UK2Node_SerializeTrackerTest : public UK2Node
{
	GENERATED_BODY()

public:

	/** Whether this node was serialized by a saving reference collector. */
	bool bSerializedByReferenceCollector = false;

	/** Whether this node was serialized by a saving reference collector while a package was being saved. */
	bool bSerializedByReferenceCollectorWhileSavingPackage = false;

public:

	// UObject interface.
	virtual void Serialize(FArchive& Ar) override;
};
