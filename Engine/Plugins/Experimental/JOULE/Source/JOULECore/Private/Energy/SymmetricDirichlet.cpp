// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "JOULECore/Internal/JOULE/Energy/SymmetricDirichlet.h"
#include "JOULECore/Internal/JOULE/Core/Geometry.h"
#include "JOULECore/Internal/JOULE/Core/MathTypes.h"
#include "JOULECore/Internal/JOULE/Mesh/Mesh.h"
#include "HAL/Platform.h"

// TODO: SLIM

static void SdLeftRight(const JOULE::FMesh& Mesh, const JOULE::MatX& V, int32 Tri, double& OutLeft, double& OutRight)
{
	const JOULE::Vec2 U1 = V.row(Mesh.F(Tri, 0));
	const JOULE::Vec2 U2 = V.row(Mesh.F(Tri, 1));
	const JOULE::Vec2 U3 = V.row(Mesh.F(Tri, 2));
	const JOULE::Vec2 U2m1 = U2 - U1;
	const JOULE::Vec2 U3m1 = U3 - U1;

	const double AreaU = JOULE::Geometry::AreaUV(U2m1, U3m1);
	const double AreaSq = Mesh.TriAreaSq(Tri);
	OutLeft = 1.0 + AreaSq / (AreaU * AreaU);
	OutRight = (U3m1.dot(U3m1) * Mesh.E0SqLen(Tri) + U2m1.dot(U2m1) * Mesh.E1SqLen(Tri)) / (4.0 * AreaSq)
	         - U3m1.dot(U2m1) * Mesh.E0DotE1(Tri) / (2.0 * AreaSq);
}

double JOULE::SD::EnergyValue(const FMesh& Mesh, const MatX& V, bool bUniform)
{
	double Total = 0.0;

	for (int32 Tri = 0; Tri < Mesh.NumFaces(); ++Tri)
	{
		double Left;
		double Right;
		SdLeftRight(Mesh, V, Tri, Left, Right);

		const double Weight = bUniform ? 1.0 : Mesh.TriWeight(Tri);
		Total += Weight * Left * Right;
	}

	return Total;
}

JOULE::VecX JOULE::SD::EnergyPerElem(const FMesh& Mesh, const MatX& V)
{
	VecX Out(Mesh.NumFaces());

	for (int32 Tri = 0; Tri < Mesh.NumFaces(); ++Tri)
	{
		double Left;
		double Right;
		SdLeftRight(Mesh, V, Tri, Left, Right);

		Out(Tri) = Left * Right;
	}

	return Out;
}
