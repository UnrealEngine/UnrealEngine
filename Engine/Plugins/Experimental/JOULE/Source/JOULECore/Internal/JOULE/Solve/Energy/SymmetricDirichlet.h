// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "JOULECore/Internal/JOULE/Core/Mesh.h"

namespace JOULE::SD
{
	inline constexpr double SDIsometry = 4.0;
	
	double EnergyValue(const FMesh& Mesh, const MatX& V, bool bUniform = false);

	double Distortion(const FMesh& Mesh, const MatX& V);

	VecX EnergyPerElem(const FMesh& Mesh, const MatX& V);
}
