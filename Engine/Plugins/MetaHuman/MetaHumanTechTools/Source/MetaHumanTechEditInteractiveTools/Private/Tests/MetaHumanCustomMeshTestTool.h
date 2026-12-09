// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Tools/MetaHumanConformFromCustomMeshInteractiveTool.h"

#include "MetaHumanCustomMeshTestTool.generated.h"

/** Exercises the tool's target lifecycle independently of tracking model availability. */
UCLASS(Transient)
class UMetaHumanCustomMeshTestTool : public UMetaHumanConformFromCustomMeshInteractiveTool
{
	GENERATED_BODY()
protected:
	virtual void SetupMechanics() override
	{
	}
};
