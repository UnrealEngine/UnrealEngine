// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "ComponentVisualizer.h"

namespace verse
{
	class decal_component;
}

class FDecalEntityComponentVisualizer : public  FComponentVisualizer
{
public:
	//~ Begin FComponentVisualizer Interface
	virtual void DrawVisualization(const UActorComponent* Component, const FSceneView* View, FPrimitiveDrawInterface* PDI) override;
	//~ End FComponentVisualizer Interface

	static const UActorComponent* GetActorComponentForVisualizer(verse::decal_component* Component);
};
