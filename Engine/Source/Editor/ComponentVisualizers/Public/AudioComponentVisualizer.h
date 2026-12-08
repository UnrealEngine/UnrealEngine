// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "AttenuatedComponentVisualizer.h"
#include "Components/AudioComponent.h"
#include "ShowFlags/EditorShowFlags.h"

class FAudioComponentVisualizer : public TAttenuatedComponentVisualizer<UAudioComponent>
{
private:
	virtual bool IsVisualizerEnabled(const FEngineShowFlags& ShowFlags) const override
	{
		return ShowFlags.As<FEditorShowFlags>().AudioRadius;
	}
};
