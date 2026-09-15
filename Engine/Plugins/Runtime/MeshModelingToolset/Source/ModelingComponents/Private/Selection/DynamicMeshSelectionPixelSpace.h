// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Math/IntRect.h"

namespace UE::Geometry
{

struct FDynamicMeshSelectionPixelSpace
{
	FIntRect ViewRect;
	FIntRect UnscaledViewRect;

	bool IsValid() const
	{
		return ViewRect.Area() > 0 && UnscaledViewRect.Area() > 0;
	}
};

} // namespace UE::Geometry
