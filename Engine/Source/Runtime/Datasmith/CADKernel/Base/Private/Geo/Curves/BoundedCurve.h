// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.
#pragma once

#include "Geo/Curves/Curve.h"

namespace UE::CADKernel
{

class FBoundedCurve : public FCurve
{
	friend class FEntity;

protected:

	TSharedPtr<FCurve> Curve;

	FBoundedCurve(TSharedRef<FCurve> InCurve, const FLinearBoundary& InBoundary, int8 InDimension)
		: FCurve(InBoundary, InDimension)
		, Curve(InCurve)
	{
	}

	FBoundedCurve() = default;

public:

	virtual void Serialize(FCADKernelArchive& Ar) override
	{
		FCurve::Serialize(Ar);
		SerializeIdent(Ar, Curve);
	}

	virtual void SpawnIdent(FDatabase& Database) override
	{
		if (!FEntity::SetId(Database))
		{
			return;
		}

		Curve->SpawnIdent(Database);
	}

	virtual void ResetMarkersRecursively() const override
	{
		ResetMarkers();
		Curve->ResetMarkersRecursively();
	}

#ifdef CADKERNEL_DEV
	CADKERNEL_API virtual FInfoEntity& GetInfo(FInfoEntity&) const override;
#endif

	virtual ECurve GetCurveType() const override
	{
		return ECurve::BoundedCurve;
	}

	TSharedRef<const FCurve> GetBaseCurve()
	{
		return Curve.ToSharedRef();
	}

	CADKERNEL_API virtual TSharedPtr<FEntityGeom> ApplyMatrix(const FMatrixH& InMatrix) const override;
	CADKERNEL_API virtual void Offset(const FVector& OffsetDirection) override;

	CADKERNEL_API virtual void EvaluatePoint(double Coordinate, FCurvePoint& OutPoint, int32 DerivativeOrder = 0) const override;
	CADKERNEL_API virtual void Evaluate2DPoint(double Coordinate, FCurvePoint2D& OutPoint, int32 DerivativeOrder = 0) const override;

	CADKERNEL_API virtual void FindNotDerivableCoordinates(const FLinearBoundary& InBoundary, int32 DerivativeOrder, TArray<double>& OutNotDerivableCoordinates) const override;

	CADKERNEL_API virtual TSharedPtr<FCurve> MakeBoundedCurve(const FLinearBoundary& InBoundary) override;
};

} // namespace UE::CADKernel

