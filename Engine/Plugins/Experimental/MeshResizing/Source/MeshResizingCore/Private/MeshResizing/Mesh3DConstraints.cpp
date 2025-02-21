// Copyright Epic Games, Inc. All Rights Reserved.

#include "MeshResizing/Mesh3DConstraints.h"
#include "DynamicMesh/DynamicMesh3.h"

namespace UE::MeshResizing
{
	static bool DO_NAN_CHECK = true;
	static double LENGTH_CHECK = 2.;

	FShearConstraint::FShearConstraint(float ShearConstraintStrength, const TArray<float>& ShearConstraintWeights, const int32 InNumParticles)
	: NumParticles(InNumParticles)
	, ShearWeightMap(Chaos::Softs::FSolverVec2(0.f, ShearConstraintStrength), ShearConstraintWeights, NumParticles)
	{
		if (!ShearWeightMap.HasWeightMap())
		{
			// Treat as constant EdgeRotationStrength rather than constant 0
			ShearWeightMap.SetWeightedValue(Chaos::Softs::FSolverVec2(ShearConstraintStrength, ShearConstraintStrength));
		}
	}

	void FShearConstraint::Apply(UE::Geometry::FDynamicMesh3& ResizedMesh, const UE::Geometry::FDynamicMesh3& InitialResizedMesh, const UE::Geometry::FDynamicMesh3& BaseMesh) const
	{
		check(ResizedMesh.MaxVertexID() <= NumParticles);
		using namespace UE::Geometry;
		using namespace Chaos::Softs;

		// Do a Jacobi update
		UE::Geometry::FDynamicMesh3 ResizedMesh0;
		ResizedMesh0.Copy(ResizedMesh);

		for (int32 TriIndex : ResizedMesh.TriangleIndicesItr())
		{
			const FIndex3i& Tri = ResizedMesh.GetTriangleRef(TriIndex);
			if (!ensure(BaseMesh.IsVertex(Tri[0]) && BaseMesh.IsVertex(Tri[1]) && BaseMesh.IsVertex(Tri[2])))
			{
				continue;
			}
			const float Shear0 = ShearWeightMap.GetValue(Tri[0]);
			const float Shear1 = ShearWeightMap.GetValue(Tri[1]);
			const float Shear2 = ShearWeightMap.GetValue(Tri[2]);
			if (Shear0 == 0.f && Shear1 == 0.f && Shear2 == 0.f)
			{
				continue;
			}

			// calculate the transformation between the current resized mesh and the base mesh.
			// Using Chaos notation of P = deforming positions, X = base positions
			const FVector3d& X0 = BaseMesh.GetVertexRef(Tri[0]);
			const FVector3d& X1 = BaseMesh.GetVertexRef(Tri[1]);
			const FVector3d& X2 = BaseMesh.GetVertexRef(Tri[2]);

			const FVector3d X10 = X1 - X0;
			const FVector3d X20 = X2 - X0;
			const FVector3d X10xX20 = FVector3d::CrossProduct(X10, X20).GetSafeNormal(UE_SMALL_NUMBER);

			// If the base triangle is degenerate, we won't be able to find the transformation.
			if (X10xX20.IsNearlyZero())
			{
				continue;
			}

			const FVector3d P0 = ResizedMesh0.GetVertex(Tri[0]);
			const FVector3d P1 = ResizedMesh0.GetVertex(Tri[1]);
			const FVector3d P2 = ResizedMesh0.GetVertex(Tri[2]);
			const FVector3d P10 = P1 - P0;
			const FVector3d P20 = P2 - P0;
			const FVector3d P10xP20 = FVector3d::CrossProduct(P10, P20).GetSafeNormal(UE_SMALL_NUMBER);
			if (P10xP20.IsNearlyZero())
			{
				continue;
			}
			const FMatrix3d PMat(P10, P20, P10xP20, false);
			const FMatrix3d XMat(X10, X20, X10xX20, false);
			const FMatrix3d XMatInv = XMat.Inverse();
			const FMatrix3d TransformMat = PMat * XMatInv;
			const FMatrix3d TransformMatT = TransformMat.Transpose();

			TMatrix<double> TransformMat44(TransformMatT.Row0, TransformMatT.Row1, TransformMatT.Row2, FVector3d::ZeroVector);

			check(TransformMat44.TransformPosition(X10).Equals(P10));
			check(TransformMat44.TransformPosition(X20).Equals(P20));
			check(TransformMat44.TransformPosition(X10xX20).Equals(P10xP20));

			TVector<double> Scale = TransformMat44.ExtractScaling();
			if (TransformMat44.Determinant() < 0.f)
			{
				// Assume it is along X and modify transform accordingly. 
				// It doesn't actually matter which axis we choose, the 'appearance' will be the same
				Scale.X *= -1.f;
				TransformMat44.SetAxis(0, -TransformMat44.GetScaledAxis(EAxis::X));
			}

			TQuat<double> InRotation = TQuat<double>(TransformMat44);


			const FVector3d PInit0 = InitialResizedMesh.GetVertex(Tri[0]);
			const FVector3d PInit1 = InitialResizedMesh.GetVertex(Tri[1]);
			const FVector3d PInit2 = InitialResizedMesh.GetVertex(Tri[2]);

			FVector3d P10New = X10.GetSafeNormal() * (PInit1 - PInit0).Length();// *Scale;
			P10New = InRotation.RotateVector(P10New);
			check(!DO_NAN_CHECK || !P10New.ContainsNaN());

			FVector3d P20New = X20.GetSafeNormal() * (PInit2 - PInit0).Length();// *Scale;
			P20New = InRotation.RotateVector(P20New);
			check(!DO_NAN_CHECK || !P20New.ContainsNaN());
			const FVector3d Delta20 = P20New - P20;
			const FVector3d Delta10 = P10New - P10;

			//check(!DO_NAN_CHECK || Delta20.SquaredLength() < LENGTH_CHECK);
			//check(!DO_NAN_CHECK || Delta10.SquaredLength() < LENGTH_CHECK);
			const FVector3d P1New = ResizedMesh.GetVertex(Tri[1]) + Shear1 * Delta10;
			const FVector3d P2New = ResizedMesh.GetVertex(Tri[2]) + Shear2 * Delta20;
			const FVector3d P0New = ResizedMesh.GetVertex(Tri[0]) - Shear0 * (Delta10 + Delta20);

			ResizedMesh.SetVertex(Tri[0], P0New);
			ResizedMesh.SetVertex(Tri[1], P1New);
			ResizedMesh.SetVertex(Tri[2], P2New);
		}
	}
}