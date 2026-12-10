// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.
#pragma once

#include "Geo/Surfaces/Surface.h"

namespace UE::CADKernel
{
class FCurve;
class FNURBSSurface;

class FRuledSurface : public FSurface
{
	friend FEntity;

protected:
	TSharedPtr<FCurve> Curves[2];

	FRuledSurface(const double InToleranceGeometric, TSharedPtr<FCurve> InCurveU, TSharedPtr<FCurve> InCurveV)
		: FSurface(InToleranceGeometric, 0., 1., 0., 1.)
	{
		Curves[0] = InCurveU;
		Curves[1] = InCurveV;
		ComputeDefaultMinToleranceIso();
	}

	FRuledSurface() = default;

public:

	virtual void Serialize(FCADKernelArchive& Ar) override
	{
		FSurface::Serialize(Ar);
		SerializeIdent(Ar, Curves[0]);
		SerializeIdent(Ar, Curves[1]);
	}

	CADKERNEL_API virtual void SpawnIdent(FDatabase& Database) override;
	CADKERNEL_API virtual void ResetMarkersRecursively() const override;

	ESurface GetSurfaceType() const override
	{
		return ESurface::Ruled;
	}

	const TSharedPtr<FCurve>& GetCurve(EIso Iso) const
	{
		return Curves[Iso];
	}

#ifdef CADKERNEL_DEV
	CADKERNEL_API virtual FInfoEntity& GetInfo(FInfoEntity&) const override;
#endif

	CADKERNEL_API virtual TSharedPtr<FEntityGeom> ApplyMatrix(const FMatrixH& InMatrix) const override;

	CADKERNEL_API virtual void EvaluatePoint(const FVector2d& InSurfacicCoordinate, FSurfacicPoint& OutPoint3D, int32 InDerivativeOrder = 0) const override;
	CADKERNEL_API virtual void EvaluatePointGrid(const FCoordinateGrid& Coordinates, FSurfacicSampling& OutPoints, bool bComputeNormals = false) const override;

	CADKERNEL_API virtual void LinesNotDerivables(const FSurfacicBoundary& Bounds, int32 InDerivativeOrder, FCoordinateGrid& OutCoordinates) const override;

	CADKERNEL_API virtual void Presample(const FSurfacicBoundary& InBoundaries, FCoordinateGrid& OutCoordinates) override;

};

} // namespace UE::CADKernel

