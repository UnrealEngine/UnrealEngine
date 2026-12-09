// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "JOULECore/Internal/JOULE/Core/MathTypes.h"
#include "JOULECore/Internal/JOULE/Mesh/Mesh.h"

namespace JOULE::SD
{
	inline constexpr double SDIsometry = 4.0;
	
	double EnergyValue(const FMesh& Mesh, const MatX& V, bool bUniform = false);

	inline double Distortion(const FMesh& Mesh, const MatX& V)
	{
		return EnergyValue(Mesh, V, false);
	}

	VecX EnergyPerElem(const FMesh& Mesh, const MatX& V);
}
