// Copyright Epic Games, Inc. All Rights Reserved.
#pragma once

#include "Core/Types.h"
#include "Math/MathConst.h"

// this will eventually be reconciled with what the Geometry team is using.
namespace UE::CADKernel
{

class FPoint2D;

class CADKERNEL_API FPoint
{
public:
	union
	{
		struct
		{
			double X;
			double Y;
			double Z;
		};

		UE_DEPRECATED(all, "For internal use only")
		double XYZ[3];
	};

public:

	/** A zero point (0,0,0)*/
	static const FPoint ZeroPoint;
	static const FPoint UnitPoint;
	static const FPoint FarawayPoint;
	static const int32 Dimension;

	explicit FPoint(double InCoordX = 0., double InCoordY = 0., double InCoordZ = 0.)
	{
		X = InCoordX; Y = InCoordY; Z = InCoordZ;
	}

	FPoint(const FPoint2D& InPoint2D);

	FPoint(const double* const InPoint)
		: X(InPoint[0])
		, Y(InPoint[1])
		, Z(InPoint[2])
	{
	}

	FPoint(const FPoint& Point)
		: X(Point.X)
		, Y(Point.Y)
		, Z(Point.Z)
	{
	}

	constexpr double& operator[](int32 Index)
	{
PRAGMA_DISABLE_DEPRECATION_WARNINGS
		return XYZ[Index];
PRAGMA_ENABLE_DEPRECATION_WARNINGS
	}

	constexpr double operator[](int32 Index) const
	{
PRAGMA_DISABLE_DEPRECATION_WARNINGS
		return XYZ[Index];
PRAGMA_ENABLE_DEPRECATION_WARNINGS
	}

	bool operator==(const FPoint& Point) const
	{
		return FMath::IsNearlyEqual(X, Point.X) && FMath::IsNearlyEqual(Y, Point.Y) && FMath::IsNearlyEqual(Z, Point.Z);
	}

	bool operator!=(const FPoint& Point) const
	{
		return !(*this == Point);
	};

	FPoint operator+(const FPoint& Point) const
	{
		return FPoint(X + Point.X, Y + Point.Y, Z + Point.Z);
	}

	FPoint operator+(const FVector& Point) const
	{
		return FPoint(X + Point.X, Y + Point.Y, Z + Point.Z);
	}

	FPoint operator+(const FVector3f& Point) const
	{
		return FPoint(X + Point.X, Y + Point.Y, Z + Point.Z);
	}

	FPoint operator-(const FPoint& Point) const
	{
		return FPoint(X - Point.X, Y - Point.Y, Z - Point.Z);
	}

	FPoint operator^(const FPoint& Point) const
	{
		return FPoint(Y * Point.Z - Z * Point.Y, Z * Point.X - X * Point.Z, X * Point.Y - Y * Point.X);
	}

	double operator*(const FPoint& Point) const
	{
		return X * Point.X + Y * Point.Y + Z * Point.Z;
	}

	double operator|(const FPoint& Point) const
	{
		return X * Point.X + Y * Point.Y + Z * Point.Z;
	}

	FPoint operator*(double Scale) const
	{
		return FPoint(X * Scale, Y * Scale, Z * Scale);
	}

	FPoint operator/(double InvScale) const
	{
		if (FMath::IsNearlyZero(InvScale))
		{
			return *this;
		}
		return FPoint(X / InvScale, Y / InvScale, Z / InvScale);
	}

	FPoint operator-() const
	{
		return FPoint(-X, -Y, -Z);
	}

	FPoint& operator=(const FPoint& Point)
	{
		X = Point.X;
		Y = Point.Y;
		Z = Point.Z;
		return *this;
	}

	FPoint& operator+=(const FPoint& Point)
	{
		X += Point.X;
		Y += Point.Y;
		Z += Point.Z;
		return *this;
	}

	FPoint& operator+=(const FVector& Point)
	{
		X += Point.X;
		Y += Point.Y;
		Z += Point.Z;
		return *this;
	}

	FPoint& operator+=(const FVector3f& Point)
	{
		X += Point.X;
		Y += Point.Y;
		Z += Point.Z;
		return *this;
	}

	FPoint& operator-=(const FPoint& Point)
	{
		X -= Point.X;
		Y -= Point.Y;
		Z -= Point.Z;
		return *this;
	}

	FPoint& operator*=(double Scale)
	{
		X *= Scale;
		Y *= Scale;
		Z *= Scale;
		return *this;
	}

	void NonUniformScale(const FPoint& Scale)
	{
		X *= Scale.X;
		Y *= Scale.Y;
		Z *= Scale.Z;
	}

	FPoint& operator/=(double InvScale)
	{
		if (FMath::IsNearlyZero(InvScale))
		{
			return *this;
		}

		X /= InvScale;
		Y /= InvScale;
		Z /= InvScale;
		return *this;
	}

	bool operator<(const FPoint& Other) const
	{
		int32 Compare = RealCompare(X, Other.X);
		if (Compare < 0)
		{
			return true;
		}
		if (Compare > 0)
		{
			return false;
		}

		Compare = RealCompare(Y, Other.Y);
		if (Compare < 0)
		{
			return true;
		}
		if (Compare > 0)
		{
			return false;
		}

		Compare = RealCompare(Z, Other.Z);
		return (Compare < 0);
	}

	operator FVector() const
	{
		return FVector(X, Y, Z);
	}

	operator FVector3f() const
	{
		return FVector3f((float)X, (float)Y, (float)Z);
	}

	void SetMin(const FPoint& Point)
	{
		X = FMath::Min(X, Point.X);
		Y = FMath::Min(Y, Point.Y);
		Z = FMath::Min(Z, Point.Z);
	}

	void SetMax(const FPoint& Point)
	{
		X = FMath::Max(X, Point.X);
		Y = FMath::Max(Y, Point.Y);
		Z = FMath::Max(Z, Point.Z);
	}

	void Set(double InCoordX = 0., double InCoordY = 0., double InCoordZ = 0.)
	{
		X = InCoordX;
		Y = InCoordY;
		Z = InCoordZ;
	}

	void Set(double* InCoordinates)
	{
		X = InCoordinates[0];
		Y = InCoordinates[1];
		Z = InCoordinates[2];
	}

	double Length() const
	{
		return FMath::Sqrt((X * X) + (Y * Y) + (Z * Z));
	}

	double SquareLength() const
	{
		return (X * X) + (Y * Y) + (Z * Z);
	}

	FPoint& Normalize()
	{
		double Norm = Length();
		if (FMath::IsNearlyZero(Norm))
		{
			*this = FPoint::UnitPoint.Normalize();
		}
		else
		{
			*this /= Norm;
		}
		return *this;
	}

	FPoint Normalize() const 
	{
		double Norm = Length();
		if (FMath::IsNearlyZero(Norm))
		{
			return FPoint::UnitPoint.Normalize();
		}
		else
		{
			return *this / Norm;
		}
	}

	FPoint Middle(const FPoint& Point) const
	{
		return FPoint(0.5 * (X + Point.X), 0.5 * (Y + Point.Y), 0.5 * (Z + Point.Z));
	}

	double Distance(const FPoint& Point) const
	{
		return FMath::Sqrt(FMath::Square(Point.X - X) + FMath::Square(Point.Y - Y) + FMath::Square(Point.Z - Z));
	}

	double SquareDistance(const FPoint& Point) const
	{
		return FMath::Square(Point.X - X) + FMath::Square(Point.Y - Y) + FMath::Square(Point.Z - Z);
	}

	double ComputeCosinus(const FPoint& OtherVector) const
	{
		FPoint ThisNormalized = *this;
		FPoint OtherNormalized = OtherVector;

		ThisNormalized.Normalize();
		OtherNormalized.Normalize();

		double Cosinus = ThisNormalized * OtherNormalized;

		return FMath::Max(-1.0, FMath::Min(Cosinus, 1.0));
	}

	double ComputeSinus(const FPoint& OtherVector) const
	{
		FPoint ThisNormalized = *this;
		FPoint OtherNormalized = OtherVector;

		ThisNormalized.Normalize();
		OtherNormalized.Normalize();

		FPoint SinusPoint = ThisNormalized ^ OtherNormalized;
		double Sinus = SinusPoint.Length();
		return FMath::Min(Sinus, 1.0);
	}

	double ComputeAngle(const FPoint& OtherVector) const
	{
		double CosAngle = ComputeCosinus(OtherVector);
		return acos(CosAngle);
	}

	double SignedAngle(const FPoint& Vector2, const FPoint& Normal) const;

	/**
	 * Return the projection of the point on the diagonal axis (of vector (1,1,1))
	 * i.e. return X + Y + Z
	 */
	double DiagonalAxisCoordinate() const
	{
		return X + Y + Z;
	}

	static double MixedTripleProduct(const FPoint& VectorA, const FPoint& VectorB, const FPoint& VectorC)
	{
		return VectorA * (VectorB ^ VectorC);
	}

	friend FArchive& operator<<(FArchive& Ar, FPoint& Point)
	{
		Ar.Serialize(&Point, sizeof(FPoint));
		return Ar;
	}

	friend FPoint Abs(const FPoint& Point)
	{
		double PointX = FMath::Abs(Point.X);
		double PointY = FMath::Abs(Point.Y);
		double PointZ = FMath::Abs(Point.Z);
		return FPoint(PointX, PointY, PointZ);
	}

	bool Equals(const FPoint& Other, double Tolerance = UE_DOUBLE_SMALL_NUMBER) const
	{
		return FMath::IsNearlyEqual(X, Other.X, Tolerance) && FMath::IsNearlyEqual(Y, Other.Y, Tolerance) && FMath::IsNearlyEqual(Z, Other.Z, Tolerance);
	}
};

class CADKERNEL_API FPoint2D
{
public:
	union
	{
		struct
		{
			double X;
			double Y;
		};

		UE_DEPRECATED(all, "For internal use only")
		double XY[2];
	};


public:

	/** A zero point (0,0,0)*/
	static const FPoint2D ZeroPoint;
	static const FPoint2D FarawayPoint;
	static const int32 Dimension;

	FPoint2D()
	{
		X = Y = 0.0;
	}

	FPoint2D(double NewU, double NewV)
		: X(NewU)
		, Y(NewV)
	{
	}

	FPoint2D(const FPoint& Point)
		: X(Point.X)
		, Y(Point.Y)
	{
	}

	FPoint2D(const FPoint2D& Point)
		: X(Point.X)
		, Y(Point.Y)
	{
	}

	FPoint2D& operator=(const FPoint2D& Point)
	{
		X = Point.X;
		Y = Point.Y;
		return *this;
	}

	FPoint2D Rotate(double Theta)
	{
		return FPoint2D(X * cos(Theta) - Y * sin(Theta), X * sin(Theta) + Y * cos(Theta));
	}

	FPoint2D Middle(const FPoint2D& Point) const
	{
		return FPoint(0.5 * (X + Point.X), 0.5 * (Y + Point.Y));
	}

	double Distance(const FPoint2D& Point) const
	{
		return FMath::Sqrt(SquareDistance(Point));
	}

	double SquareDistance(const FPoint2D& Point) const
	{
		return FMath::Square(Point.X - X) + FMath::Square(Point.Y - Y);
	}

	double Length() const
	{
		return FMath::Sqrt(SquareLength());
	}

	double SquareLength() const
	{
		return FMath::Square(X) + FMath::Square(Y);
	}

	FPoint2D& Normalize(double& Norm)
	{
		Norm = Length();
		if (FMath::IsNearlyZero(Norm))
		{
			X = Y = 0.0;
		}
		else
		{
			X /= Norm;
			Y /= Norm;
		}
		return *this;
	}

	FPoint2D& Normalize()
	{
		double Norm = 0;
		return Normalize(Norm);
	}

	constexpr double& operator[](int32 Index)
	{
PRAGMA_DISABLE_DEPRECATION_WARNINGS
		return XY[Index];
PRAGMA_ENABLE_DEPRECATION_WARNINGS
	}

	constexpr double operator[](int32 Index) const
	{
PRAGMA_DISABLE_DEPRECATION_WARNINGS
		return XY[Index];
PRAGMA_ENABLE_DEPRECATION_WARNINGS
	}

	bool operator==(const FPoint2D& Point) const
	{
		return FMath::IsNearlyEqual(X, Point.X) && FMath::IsNearlyEqual(Y, Point.Y);
	}

	bool operator<(const FPoint2D& other) const
	{
		int32 cmp = RealCompare(X, other.X);
		if (cmp < 0)
		{
			return true;
		}
		if (cmp > 0)
		{
			return false;
		}

		cmp = RealCompare(Y, other.Y);
		return (cmp < 0);
	}

	void Set(double NewU, double NewV = 0.)
	{
		X = NewU;
		Y = NewV;
	}

	void Set(double* NewCoordinate)
	{
		X = NewCoordinate[0];
		Y = NewCoordinate[1];
	}

	FPoint2D operator+(const FPoint2D& Point) const
	{
		return FPoint2D(X + Point.X, Y + Point.Y);
	}

	FPoint2D operator-(const FPoint2D& Point) const
	{
		return FPoint2D(X - Point.X, Y - Point.Y);
	}

	double operator*(const FPoint2D& Point) const
	{
		return X * Point.X + Y * Point.Y;
	}

	double operator|(const FPoint2D& Point) const
	{
		return X * Point.X + Y * Point.Y;
	}

	double operator^(const FPoint2D& Point) const
	{
		return (X * Point.Y - Y * Point.X);
	}

	FPoint2D operator*(double Scale) const
	{
		return FPoint2D(X * Scale, Y * Scale);
	}

	FPoint2D operator/(double InvScale) const
	{
		if (FMath::IsNearlyZero(InvScale))
		{
			return *this;
		}

		return FPoint2D(X / InvScale, Y / InvScale);
	}

	FPoint2D operator-() const
	{
		return FPoint2D(-X, -Y);
	}

	FPoint2D& operator+=(const FPoint2D& Point)
	{
		X += Point.X;
		Y += Point.Y;
		return *this;
	}

	FPoint2D& operator-=(const FPoint2D& Point)
	{
		X -= Point.X;
		Y -= Point.Y;
		return *this;
	}

	FPoint2D& operator*=(double Scale)
	{
		X *= Scale;
		Y *= Scale;
		return *this;
	}

	FPoint2D& operator/=(double InvScale)
	{
		if (FMath::IsNearlyZero(InvScale))
		{
			return *this;
		}

		X /= InvScale;
		Y /= InvScale;
		return *this;
	}

	double ComputeCosinus(const FPoint2D& OtherVector) const
	{
		FPoint2D ThisNormalized = *this;
		FPoint2D OtherNormalized = OtherVector;

		ThisNormalized.Normalize();
		OtherNormalized.Normalize();

		double Cosinus = ThisNormalized * OtherNormalized;

		return FMath::Max(-1.0, FMath::Min(Cosinus, 1.0));
	}

	FPoint2D GetPerpendicularVector()
	{
		return FPoint2D(-Y, X);
	}

	/**
	 * Return the projection of the point on the diagonal axis (of vector (1,1))
	 * i.e. return X + Y
	 */
	double DiagonalAxisCoordinate() const
	{
		return X + Y;
	}

	friend FArchive& operator<<(FArchive& Ar, FPoint2D& Point)
	{
		Ar.Serialize(&Point, sizeof(FPoint2D));
		return Ar;
	}

	friend FPoint2D Abs(const FPoint2D& Point)
	{
		double PointU = FMath::Abs(Point.X);
		double PointV = FMath::Abs(Point.Y);
		return { PointU, PointV };
	}

	friend FPoint2D Max(const FPoint2D& PointA, const FPoint2D& PointB)
	{
		return { FMath::Max(PointA.X, PointB.X), FMath::Max(PointA.Y, PointB.Y) };
	}

	bool Equals(const FPoint2D& Other, double Tolerance = UE_DOUBLE_SMALL_NUMBER) const
	{
		return FMath::IsNearlyEqual(X, Other.X, Tolerance) && FMath::IsNearlyEqual(Y, Other.Y, Tolerance);
	}
};

inline FPoint::FPoint(const FPoint2D& Point)
{
	X = Point.X; Y = Point.Y; Z = 0.0;
}

typedef FPoint2D FSurfacicTolerance;

inline FPoint operator*(double Scale, const FPoint& Point)
{
	return FPoint(Point.X * Scale, Point.Y * Scale, Point.Z * Scale);
}

inline FPoint operator*(float Scale, const FPoint& Point)
{
	double ScaleD = static_cast<double>(Scale);
	return FPoint(Point.X * ScaleD, Point.Y * ScaleD, Point.Z * ScaleD);
}

inline FPoint2D operator*(double Scale, const FPoint2D& Point)
{
	return FPoint2D(Point.X * Scale, Point.Y * Scale);
}

inline FPoint2D operator*(float Scale, const FPoint2D& Point)
{
	double ScaleD = static_cast<double>(Scale);
	return FPoint2D(Point.X * ScaleD, Point.Y * ScaleD);
}

class FVectorUtil
{
public:
	static CADKERNEL_API const FVector4d FarawayPoint4D;
	static CADKERNEL_API const FVector FarawayPoint3D;
	static CADKERNEL_API const FVector2d FarawayPoint2D;

	static FPoint2D FromVector(const FPoint& Src)
	{
		return FPoint2D(Src.X, Src.Y);
	}

	static FPoint FromBuffer(const double* const Src)
	{
		return FPoint(Src[0], Src[1], Src[2]);
	}

	static void SetPoint(FPoint& Point, const double* const Src)
	{
		Point.X = Src[0];
		Point.Y = Src[1];
		Point.Z = Src[2];
	}

	static void SetPoint(FPoint& Point, double X, double Y, double Z)
	{
		Point.X = X;
		Point.Y = Y;
		Point.Z = Z;
	}

	static void SetPoint(FPoint& Point, const FPoint2D& Point2D)
	{
		Point.X = Point2D.X;
		Point.Y = Point2D.Y;
		Point.Z = 0.;
	}

	static void SetPoint2D(FPoint2D& Point, const double* const Src)
	{
		Point.X = Src[0];
		Point.Y = Src[1];
	}

	static void SetPoint2D(FPoint2D& Point, double X, double Y)
	{
		Point.X = X;
		Point.Y = Y;
	}

	template<typename VectorType>
	static double ComputeCosinus(const VectorType& Vec1, const VectorType& Vec2)
	{
		VectorType ThisNormalized(Vec1);
		VectorType OtherNormalized(Vec2);

		ThisNormalized.Normalize();
		OtherNormalized.Normalize();

		const double Cosinus = ThisNormalized | OtherNormalized;

		return FMath::Max(-1.0, FMath::Min(Cosinus, 1.0));
	}

	static double ComputeAngle(const FPoint& Vec1, const FPoint& Vec2)
	{
		FPoint ThisNormalized(Vec1);
		FPoint OtherNormalized(Vec2);

		ThisNormalized.Normalize();
		OtherNormalized.Normalize();

		return FMath::Acos(ThisNormalized | OtherNormalized);
	}

	/**
	 * Return the projection of the point on the diagonal axis (of vector (1,1,1))
	 * i.e. return X + Y + Z
	 */
	static double DiagonalAxisCoordinate(const FVector& Vec)
	{
		return Vec.X + Vec.Y + Vec.Z;
	}

	static double DiagonalAxisCoordinate(const FVector2d& Vec)
	{
		return Vec.X + Vec.Y;
	}
};

}

inline uint32 GetTypeHash(const UE::CADKernel::FPoint& Point)
{
	return HashCombine(GetTypeHash(Point.X), HashCombine(GetTypeHash(Point.Y), GetTypeHash(Point.Z)));
}

inline uint32 GetTypeHash(const UE::CADKernel::FPoint2D& Point)
{
	return HashCombine(GetTypeHash(Point.X), GetTypeHash(Point.Y));
}

