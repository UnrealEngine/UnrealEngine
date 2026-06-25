// Copyright Epic Games, Inc. All Rights Reserved.

#include "RelativeBodyTransform.h"

void ComputeBodyTransform(
	FRelativeBodyTransform& OutTransform,
	const FTransform& BodyOffsetTfm,
	const FTransform& BoneWorldTfm,
	const FQuat ApplyDeltaRot,
	const double ApplyScale)
{
	const FQuat BodyRot = BodyOffsetTfm.GetRotation();
	const FVector BodyTrans = BodyOffsetTfm.GetTranslation();
	const FVector BodyScale = BodyOffsetTfm.GetScale3D();

	OutTransform.BoneToBody = FTransform(BodyRot.Inverse() * ApplyDeltaRot);
	OutTransform.BodyScale = BodyScale * ApplyScale;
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
	const FVector LocalScale = Transform.BodyScale.Reciprocal();
	const FTransform& GlobalTfm = Transform.BodyToGlobal;

	// Assumes the global transform's scale is uniform; non-uniform global scale skews the
	// normal direction since we apply BodyScale inversely as a vector multiply.
	return GlobalTfm.TransformVectorNoScale(BodyLocalTfm.TransformVectorNoScale(LocalNormal) * LocalScale).GetSafeNormal();
}

FVector InverseBodyTransform(const FRelativeBodyTransform& Transform, const FVector& WorldPos)
{
	const FTransform& BodyLocalTfm = Transform.BoneToBody;
	const FVector& LocalScale = Transform.BodyScale;
	const FTransform& GlobalTfm = Transform.BodyToGlobal;

	return BodyLocalTfm.InverseTransformPositionNoScale(GlobalTfm.InverseTransformPosition(WorldPos) / LocalScale);
}
