// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "CoreTypes.h"
#include "Math/Axis.h"
#include "Math/Matrix.h"
#include "Math/Vector.h"

#define UE_API DATAFLOWSTROKEFIELD_API

struct FDataflowStrokeCurve;

namespace UE::Dataflow::StrokeCurves
{
	/** Axis aligned plane, at Offset centimetres along Axis */
	struct FMirrorPlane
	{
		EAxis::Type Axis = EAxis::X;
		double Offset = 0.0;

		/** 0, 1 or 2, for indexing a vector */
		UE_API int32 GetAxisIndex() const;

		UE_API FVector ReflectPosition(const FVector& InPosition) const;
		UE_API FVector ReflectDirection(const FVector& InDirection) const;

		/** World matrix doing the reflection, for transforming a camera projection */
		UE_API FMatrix GetReflectionMatrix() const;
	};

	/** Reflect positions and normals, keeping the point order so the stroke direction is reflected too */
	UE_API void MirrorCurve(const FMirrorPlane& InPlane, FDataflowStrokeCurve& InOutCurve);
}

#undef UE_API
