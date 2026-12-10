// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "EdMode.h"

// Editor mode for the Gaussian Splat editor viewport that enables the new transform gizmo
class FGaussianSplatEditorEdMode : public FEdMode
{
public:
	static inline const FEditorModeID Id = TEXT("GaussianSplatEditorEdMode");

	virtual bool ShouldDrawWidget() const override
	{
		return true;
	}

	virtual bool RequiresLegacyViewportInteractions() const override
	{
		return false;
	}
};
