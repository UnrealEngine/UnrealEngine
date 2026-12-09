// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "RelativeBodyTransform.h"

namespace
{
	FVector SafeScale(const FVector& InScale)
	{
		const double ScaleEps = 1e-4;
		return FVector::Max(InScale.GetAbs(), FVector(ScaleEps));
	}
}

void ComputeBodyTransform(
	FRelativeBodyTransform& OutTransform,
	const FTransform& BodyOffsetTfm,
	const FTransform& BoneWorldTfm,
	const FQuat& ApplyDeltaRot,
	const double ApplyScale)
{
	const FQuat BodyRot = BodyOffsetTfm.GetRotation();
	const FVector BodyTrans = BodyOffsetTfm.GetTranslation();
	const FVector BodyScale = BodyOffsetTfm.GetScale3D();

	OutTransform.BoneToBody = FTransform(BodyRot.Inverse() * ApplyDeltaRot);
	OutTransform.BodyScale = SafeScale(BodyScale * ApplyScale);
	OutTransform.BodyToGlobal = FTransform(BodyRot, BodyTrans * ApplyScale) * BoneWorldTfm;
}

FVector ApplyBodyTransform(const FRelativeBodyTransform& Transform, const FVector& LocalPos)
{
	const FTransform& BodyLocalTfm = Transform.BoneToBody;
	const FVector& LocalScale = Transform.BodyScale;
	const FTransform& GlobalTfm = Transform.BodyToGlobal;

	return GlobalTfm.TransformPosition(BodyLocalTfm.TransformPositionNoScale(LocalPos) * LocalScale);
}

FVector ApplyBodyTransformNormal(const FRelativeBodyTransform& Transform, const FVector& LocalNormal)
{
	const FTransform& BodyLocalTfm = Transform.BoneToBody;
	const FVector LocalScale = Transform.BodyScale;
	const FTransform& GlobalTfm = Transform.BodyToGlobal;

	// Assumes the global transform's scale is uniform; non-uniform global scale skews the
	// normal direction since we apply BodyScale inverse
	return GlobalTfm.TransformVectorNoScale(BodyLocalTfm.TransformVectorNoScale(LocalNormal) / LocalScale).GetSafeNormal();
}

FVector InverseBodyTransform(const FRelativeBodyTransform& Transform, const FVector& WorldPos)
{
	const FTransform& BodyLocalTfm = Transform.BoneToBody;
	const FVector& LocalScale = Transform.BodyScale;
	const FTransform& GlobalTfm = Transform.BodyToGlobal;

	return BodyLocalTfm.InverseTransformPositionNoScale(GlobalTfm.InverseTransformPosition(WorldPos) / LocalScale);
}
