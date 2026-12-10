// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.
#pragma once

#include "Core/OrientedEntity.h"
#include "Geo/Curves/Curve.h"

namespace UE::CADKernel
{
struct FCurvePoint;

class FOrientedCurve : public TOrientedEntity<FCurve>
{
public:
	FOrientedCurve(TSharedPtr<FCurve>& InEntity, EOrientation InDirection)
		: TOrientedEntity(InEntity, InDirection)
	{
	}

	FOrientedCurve()
		: TOrientedEntity()
	{
	}
};

class FCompositeCurve : public FCurve
{
	friend class FEntity;

protected:
	TArray<FOrientedCurve> Curves;
	TArray<double> Coordinates;

	CADKERNEL_API FCompositeCurve(const TArray<TSharedPtr<FCurve>>& Curves, bool bDoInversions = false);

	FCompositeCurve() = default;

public:

	virtual void Serialize(FCADKernelArchive& Ar) override
	{
		FCurve::Serialize(Ar);
		SerializeIdents(Ar, (TArray<TOrientedEntity<FEntity>>&) Curves);
		Ar.Serialize(Coordinates);
	}

	virtual void SpawnIdent(FDatabase& Database) override
	{
		if (!FEntity::SetId(Database))
		{
			return;
		}

		SpawnIdentOnEntities((TArray<TOrientedEntity<FEntity>>&) Curves, Database);
	}

	virtual void ResetMarkersRecursively() const override
	{
		ResetMarkers();
		ResetMarkersRecursivelyOnEntities((TArray<TOrientedEntity<FEntity>>&) Curves);
	}

#ifdef CADKERNEL_DEV
	CADKERNEL_API virtual FInfoEntity& GetInfo(FInfoEntity&) const override;
#endif

	virtual ECurve GetCurveType() const override
	{
		return ECurve::Composite;
	}

	CADKERNEL_API virtual TSharedPtr<FEntityGeom> ApplyMatrix(const FMatrixH& InMatrix) const override;
	CADKERNEL_API virtual void Offset(const FVector& OffsetDirection) override;

	virtual TSharedPtr<FCurve> GetCurve(int32 Index) const
	{
		return Curves[Index].Entity;
	}

	CADKERNEL_API virtual void EvaluatePoint(double Coordinate, FCurvePoint& OutPoint, int32 DerivativeOrder = 0) const override;
	CADKERNEL_API virtual void Evaluate2DPoint(double Coordinate, FCurvePoint2D& OutPoint, int32 DerivativeOrder = 0) const override;

	CADKERNEL_API virtual void FindNotDerivableCoordinates(const FLinearBoundary& InBoundary, int32 DerivativeOrder, TArray<double>& OutNotDerivableCoordinates) const override;

	CADKERNEL_API double LocalToGlobalCoordinate(int32 CurveIndex, double LocalCoordinate) const;
	CADKERNEL_API double GlobalToLocalCoordinate(int32 CurveIndex, double GlobalCoordinate) const;
};

} // namespace UE::CADKernel

