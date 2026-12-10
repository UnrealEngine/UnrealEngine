// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "StateStreamMath.h"

namespace UE::StateStream
{

/** Blendable transform for stream components: translation, rotation and scale, without the shear an FMatrix can hold
 *  (the engine's render matrices come from FTransform, which has none). 56 bytes against FMatrix's 128: the translation
 *  stays double for large worlds, the rotation and scale are float. Blends rigidly, with no adaptive correction: lerped
 *  translation and scale, shortest-path normalized lerp of the rotation. */
struct FInterpolatedTransform
{
	FInterpolatedTransform() = default;

	explicit FInterpolatedTransform(const FTransform& Transform)
		: Translation(Transform.GetTranslation())
		, Scale3D(Transform.GetScale3D())
	{
		SetRotation(Transform.GetRotation());
	}

	void SetRotation(const FQuat& InRotation)
	{
		const FQuat UnitRotation = InRotation.GetNormalized();
		Rotation[0] = float(UnitRotation.X);
		Rotation[1] = float(UnitRotation.Y);
		Rotation[2] = float(UnitRotation.Z);
		Rotation[3] = float(UnitRotation.W);
	}

	/** The matrix FTransform::ToMatrixWithScale gives for the same transform (the FQuatRotationTranslationMatrix layout).
	 *  The rotation and scale part is computed in float, as stored; only the translation is double. */
	FMatrix ToMatrixWithScale() const
	{
		const float X = Rotation[0];
		const float Y = Rotation[1];
		const float Z = Rotation[2];
		const float W = Rotation[3];
		const float X2 = X + X, Y2 = Y + Y, Z2 = Z + Z;
		const float XX = X * X2, XY = X * Y2, XZ = X * Z2;
		const float YY = Y * Y2, YZ = Y * Z2, ZZ = Z * Z2;
		const float WX = W * X2, WY = W * Y2, WZ = W * Z2;

		FMatrix Matrix;
		Matrix.M[0][0] = (1.0f - (YY + ZZ)) * Scale3D.X;
		Matrix.M[0][1] = (XY + WZ) * Scale3D.X;
		Matrix.M[0][2] = (XZ - WY) * Scale3D.X;
		Matrix.M[0][3] = 0.0;
		Matrix.M[1][0] = (XY - WZ) * Scale3D.Y;
		Matrix.M[1][1] = (1.0f - (XX + ZZ)) * Scale3D.Y;
		Matrix.M[1][2] = (YZ + WX) * Scale3D.Y;
		Matrix.M[1][3] = 0.0;
		Matrix.M[2][0] = (XZ + WY) * Scale3D.Z;
		Matrix.M[2][1] = (YZ - WX) * Scale3D.Z;
		Matrix.M[2][2] = (1.0f - (XX + YY)) * Scale3D.Z;
		Matrix.M[2][3] = 0.0;
		Matrix.M[3][0] = Translation.X;
		Matrix.M[3][1] = Translation.Y;
		Matrix.M[3][2] = Translation.Z;
		Matrix.M[3][3] = 1.0;
		return Matrix;
	}

	bool operator==(const FInterpolatedTransform& Other) const
	{
		return Translation == Other.Translation && Scale3D == Other.Scale3D && Rotation[0] == Other.Rotation[0]
			&& Rotation[1] == Other.Rotation[1] && Rotation[2] == Other.Rotation[2] && Rotation[3] == Other.Rotation[3];
	}

	FVector Translation = FVector::ZeroVector;

	/** Unit quaternion X, Y, Z, W. Four floats rather than an FQuat4f, whose 16-byte alignment would pad the struct to 64. */
	float Rotation[4] = {0.0f, 0.0f, 0.0f, 1.0f};

	FVector3f Scale3D = FVector3f::OneVector;
};
static_assert(sizeof(FInterpolatedTransform) == 56, "FInterpolatedTransform is meant to stay compact");

FORCEINLINE void StateStreamInterpolate(const FStateStreamInterpolateContext& Context, FInterpolatedTransform& Out, const FInterpolatedTransform& From,
	const FInterpolatedTransform& To)
{
	if (Context.Factor <= 0.0)
	{
		Out = From;
		return;
	}
	if (Context.Factor >= 1.0)
	{
		Out = To;
		return;
	}

	const float Factor = float(Context.Factor);
	Out.Translation = FMath::Lerp(From.Translation, To.Translation, Context.Factor);
	Out.Scale3D = FMath::Lerp(From.Scale3D, To.Scale3D, Factor);

	// Q and -Q are the same rotation: blend toward the one on From's side, which keeps the lerp short and its length
	// above 1/sqrt(2), so the normalization is always defined
	const float RotationDot = From.Rotation[0] * To.Rotation[0] + From.Rotation[1] * To.Rotation[1] + From.Rotation[2] * To.Rotation[2]
		+ From.Rotation[3] * To.Rotation[3];
	const float ToSign = RotationDot >= 0.0f ? 1.0f : -1.0f;
	float LengthSquared = 0.0f;
	for (int32 Component = 0; Component < 4; ++Component)
	{
		Out.Rotation[Component] = From.Rotation[Component] + (To.Rotation[Component] * ToSign - From.Rotation[Component]) * Factor;
		LengthSquared += Out.Rotation[Component] * Out.Rotation[Component];
	}
	const float InvLength = FMath::InvSqrt(LengthSquared);
	for (int32 Component = 0; Component < 4; ++Component)
	{
		Out.Rotation[Component] *= InvLength;
	}
}

}
