// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Math/Vector.h"

namespace JOULE
{
	struct FJOULEMesh;
	struct FJOULEResult;

	struct FRunFrame
	{
		/** Centre and scale the mesh in place; the returned frame maps back */
		static FRunFrame Normalize(FJOULEMesh& Mesh);

		/** Positions and the field frame of a result back into the input's frame */
		void Denormalize(FJOULEResult& Result) const;

		FVector3d FromUnit(const FVector3d& P) const
		{
			return P * InvScale + Center;
		}

		/** Input bbox centre */
		FVector3d Center = FVector3d::ZeroVector;

		/** Input units per working unit */
		double InvScale = 1.0;
	};
}
