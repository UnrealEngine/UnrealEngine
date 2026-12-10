// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "HAL/Platform.h"
#include "UObject/ObjectMacros.h"
#include "LevelViewportType.generated.h"

//
//	ELevelViewportType
//
UENUM()
enum ELevelViewportType : int
{
	/** Top */
	LVT_OrthoXY = 0,
	/** Right */
	LVT_OrthoXZ = 1,
	/** Back */
	LVT_OrthoYZ = 2,

	LVT_Perspective = 3,
	LVT_OrthoFreelook = 4,
	/** Bottom */
	LVT_OrthoNegativeXY = 5,
	/** Left */
	LVT_OrthoNegativeXZ = 6,
	/** Front */
	LVT_OrthoNegativeYZ = 7,

	/** Alias semantic meaning of viewport types for orthographic views */
	/** Top */
	LVT_OrthoTop = LVT_OrthoXY,
	/** Left */
	LVT_OrthoLeft = LVT_OrthoXZ,
	/** Front */
	LVT_OrthoFront = LVT_OrthoNegativeYZ,
	/** Back */
	LVT_OrthoBack = LVT_OrthoYZ,
	/** Bottom */
	LVT_OrthoBottom = LVT_OrthoNegativeXY,
	/** Right */
	LVT_OrthoRight = LVT_OrthoNegativeXZ,
	LVT_MAX = 8,

	LVT_None = 255,
};
