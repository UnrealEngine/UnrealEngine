// Copyright Epic Games, Inc. All Rights Reserved.
#pragma once

#include "Core/Types.h"
#include "Math/MathConst.h"

// this will eventually be reconciled with what the Geometry team is using.
namespace UE::CADKernel
{

struct FPoint2D;

#if 1
struct FPoint : public FVector
{
public:
	explicit FPoint(double InCoordX = 0., double InCoordY = 0., double InCoordZ = 0.)
		: FVector(InCoordX, InCoordY, InCoordZ)
	{
	}

	FPoint(const FPoint& Point)
		: FVector(Point.X, Point.Y, Point.Z)
	{
	}

	FPoint(const FVector& Point)
		: FVector(Point.X, Point.Y, Point.Z)
	{
	}
	
	FPoint(const FVector2d& InPoint2D)
		: FVector(InPoint2D.X, InPoint2D.Y, 0.)
	{
	}

	FPoint(const double* const InPoint)
		: FVector(InPoint[0], InPoint[1], InPoint[2])
	{
	}

	operator FVector3f() const
	{
		return FVector3f((float)X, (float)Y, (float)Z);
	}

	static double Distance(const FPoint& A, const FPoint& B)
	{
		return FVector::Distance(A, B);
	}

	static double DistSquared(const FPoint& A, const FPoint& B)
	{
		return FVector::DistSquared(A, B);
	}

	friend FArchive& operator<<(FArchive& Ar, FPoint& Point)
	{
		Ar.Serialize(&Point, sizeof(FPoint));
		return Ar;
	}

	// TO REMOVE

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

	//bool operator<(const FPoint& Other) const
	//{
	//	int32 Compare = RealCompare(X, Other.X);
	//	if (Compare < 0)
	//	{
	//		return true;
	//	}
	//	if (Compare > 0)
	//	{
	//		return false;
	//	}

	//	Compare = RealCompare(Y, Other.Y);
	//	if (Compare < 0)
	//	{
	//		return true;
	//	}
	//	if (Compare > 0)
	//	{
	//		return false;
	//	}

	//	Compare = RealCompare(Z, Other.Z);
	//	return (Compare < 0);
	//}

	//void SetMin(const FPoint& Point)
	//{
	//	X = FMath::Min(X, Point.X);
	//	Y = FMath::Min(Y, Point.Y);
	//	Z = FMath::Min(Z, Point.Z);
	//}

	//void SetMax(const FPoint& Point)
	//{
	//	X = FMath::Max(X, Point.X);
	//	Y = FMath::Max(Y, Point.Y);
	//	Z = FMath::Max(Z, Point.Z);
	//}

	//void Set(double InCoordX = 0., double InCoordY = 0., double InCoordZ = 0.)
	//{
	//	X = InCoordX;
	//	Y = InCoordY;
	//	Z = InCoordZ;
	//}

	//void Set(double* InCoordinates)
	//{
	//	X = InCoordinates[0];
	//	Y = InCoordinates[1];
	//	Z = InCoordinates[2];
	//}

	//double SquareLength() const
	//{
	//	return (X * X) + (Y * Y) + (Z * Z);
	//}

	//FPoint& Normalize()
	//{
	//	double Norm = Length();
	//	if (FMath::IsNearlyZero(Norm))
	//	{
	//		*this = FPoint(1.,1.,1.).Normalize();
	//	}
	//	else
	//	{
	//		*this /= Norm;
	//	}
	//	return *this;
	//}

	//FPoint Normalize() const 
	//{
	//	double Norm = Length();
	//	if (FMath::IsNearlyZero(Norm))
	//	{
	//		return FPoint(1.,1.,1.).Normalize();
	//	}
	//	else
	//	{
	//		return *this / Norm;
	//	}
	//}

	//FPoint Middle(const FPoint& Point) const
	//{
	//	return FPoint(0.5 * (X + Point.X), 0.5 * (Y + Point.Y), 0.5 * (Z + Point.Z));
	//}

	//double Distance(const FPoint& Point) const
	//{
	//	return FMath::Sqrt(FMath::Square(Point.X - X) + FMath::Square(Point.Y - Y) + FMath::Square(Point.Z - Z));
	//}

	//double SquareDistance(const FPoint& Point) const
	//{
	//	return FMath::Square(Point.X - X) + FMath::Square(Point.Y - Y) + FMath::Square(Point.Z - Z);
	//}
};

struct FPoint2D : public FVector2d
{
public:
	FPoint2D()
		: FVector2d(0., 0.)
	{
	}

	FPoint2D(double NewX, double NewY)
		: FVector2d(NewX, NewY)
	{
	}

	FPoint2D(const FPoint& Point)
		: FVector2d(Point.X, Point.Y)
	{
	}

	FPoint2D(const FPoint2D& Point)
		: FVector2d(Point.X, Point.Y)
	{
	}

	FPoint2D(const FVector2d& Point)
		: FVector2d(Point.X, Point.Y)
	{
	}

	static double Distance(const FPoint2D& A, const FPoint2D& B)
	{
		return FVector2d::Distance(A, B);
	}

	static double DistSquared(const FPoint2D& A, const FPoint2D& B)
	{
		return FVector2d::DistSquared(A, B);
	}

	friend FArchive& operator<<(FArchive& Ar, FPoint2D& Point)
	{
		Ar.Serialize(&Point, sizeof(FPoint2D));
		return Ar;
	}

	void Set(double NewX, double NewY)
	{
		FVector2d::Set(NewX, NewY);
	}
};
#endif

typedef FPoint2D FSurfacicTolerance;

class FVectorUtil
{
public:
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

