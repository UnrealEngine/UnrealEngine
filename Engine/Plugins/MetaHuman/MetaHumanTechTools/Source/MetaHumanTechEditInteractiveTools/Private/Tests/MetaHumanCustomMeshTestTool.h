// Copyright Epic Games, Inc. All Rights Reserved.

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
