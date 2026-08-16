// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "JOULECore/Internal/Core/Mesh.h"

namespace JOULE
{
	int32 MakeManifold(FMesh& Mesh);

	int32 ValidatePinches(const FMesh& Mesh, const char* Stage);
}
