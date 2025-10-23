// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "FrameTypes.h"
#include "ToolContextInterfaces.h"

class UGizmoViewContext;

namespace UE::Editor::InteractiveToolsFramework
{
	/**
	 */
	class IPlaneProvider
	{
	public:
		virtual ~IPlaneProvider() = default;

		/** Creates a plane from the given parameters, transformed into the provided coordinate space. */
		virtual Geometry::FFrame3d MakePlane(const FTransform& InTransform, const UGizmoViewContext* InViewContext, const EToolContextCoordinateSystem InCoordinateSystem, const EAxisList::Type InAxisList) const = 0;
	};
}
