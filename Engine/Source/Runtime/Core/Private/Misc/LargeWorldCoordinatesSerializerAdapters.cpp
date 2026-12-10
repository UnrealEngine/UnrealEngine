// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Misc/LargeWorldCoordinatesSerializerAdapters.h"

#include "Misc/LargeWorldCoordinatesSerializer.h" // LWCSerializerPrivate helper + NAME_ enumerators
#include "Serialization/StructuredArchive.h"

// Complete definitions of every core math variant defined below.
#include "Math/Box.h"
#include "Math/Box2D.h"
#include "Math/BoxSphereBounds.h"
#include "Math/IntPoint.h"
#include "Math/IntVector.h"
#include "Math/Matrix.h"
#include "Math/Plane.h"
#include "Math/Quat.h"
#include "Math/Ray.h"
#include "Math/Rotator.h"
#include "Math/Sphere.h"
#include "Math/Transform.h"
#include "Math/Vector.h"
#include "Math/Vector2D.h"
#include "Math/Vector4.h"

namespace UE::Math
{

bool LWCSerializeFromMismatchedTag(FVector3f& Target, FName StructTag, FStructuredArchiveSlot Slot)
{
	return ::LWCSerializerPrivate::SerializeFromMismatchedTag<FVector3d>(
		Target, StructTag, Slot, NAME_Vector, NAME_Vector3f, NAME_Vector3d);
}

bool LWCSerializeFromMismatchedTag(FVector3d& Target, FName StructTag, FStructuredArchiveSlot Slot)
{
	return ::LWCSerializerPrivate::SerializeFromMismatchedTag<FVector3f>(
		Target, StructTag, Slot, NAME_Vector, NAME_Vector3d, NAME_Vector3f);
}

bool LWCSerializeFromMismatchedTag(FBox3f& Target, FName StructTag, FArchive& Ar)
{
	return ::LWCSerializerPrivate::SerializeFromMismatchedTag<FBox3d>(
		Target, StructTag, Ar, NAME_Box, NAME_Box3f, NAME_Box3d);
}

bool LWCSerializeFromMismatchedTag(FBox3d& Target, FName StructTag, FArchive& Ar)
{
	return ::LWCSerializerPrivate::SerializeFromMismatchedTag<FBox3f>(
		Target, StructTag, Ar, NAME_Box, NAME_Box3d, NAME_Box3f);
}

bool LWCSerializeFromMismatchedTag(FBox2f& Target, FName StructTag, FArchive& Ar)
{
	return ::LWCSerializerPrivate::SerializeFromMismatchedTag<FBox2d>(
		Target, StructTag, Ar, NAME_Box2D, NAME_Box2f, NAME_Box2d);
}

bool LWCSerializeFromMismatchedTag(FBox2d& Target, FName StructTag, FArchive& Ar)
{
	return ::LWCSerializerPrivate::SerializeFromMismatchedTag<FBox2f>(
		Target, StructTag, Ar, NAME_Box2D, NAME_Box2d, NAME_Box2f);
}

bool LWCSerializeFromMismatchedTag(FInt32Point& Target, FName StructTag, FArchive& Ar)
{
	return ::LWCSerializerPrivate::SerializeFromMismatchedTag<FInt64Point>(
		Target, StructTag, Ar, NAME_IntPoint, NAME_Int32Point, NAME_Int64Point);
}

bool LWCSerializeFromMismatchedTag(FInt64Point& Target, FName StructTag, FArchive& Ar)
{
	return ::LWCSerializerPrivate::SerializeFromMismatchedTag<FInt32Point>(
		Target, StructTag, Ar, NAME_IntPoint, NAME_Int64Point, NAME_Int32Point);
}

bool LWCSerializeFromMismatchedTag(FUint32Point& Target, FName StructTag, FArchive& Ar)
{
	return ::LWCSerializerPrivate::SerializeFromMismatchedTag<FUint64Point>(
		Target, StructTag, Ar, NAME_UintPoint, NAME_Uint32Point, NAME_Uint64Point);
}

bool LWCSerializeFromMismatchedTag(FUint64Point& Target, FName StructTag, FArchive& Ar)
{
	return ::LWCSerializerPrivate::SerializeFromMismatchedTag<FUint32Point>(
		Target, StructTag, Ar, NAME_UintPoint, NAME_Uint64Point, NAME_Uint32Point);
}

bool LWCSerializeFromMismatchedTag(FInt32Vector2& Target, FName StructTag, FArchive& Ar)
{
	return ::LWCSerializerPrivate::SerializeFromMismatchedTag<FInt64Vector2>(
		Target, StructTag, Ar, NAME_IntVector2, NAME_Int32Vector2, NAME_Int64Vector2);
}

bool LWCSerializeFromMismatchedTag(FInt64Vector2& Target, FName StructTag, FArchive& Ar)
{
	return ::LWCSerializerPrivate::SerializeFromMismatchedTag<FInt32Vector2>(
		Target, StructTag, Ar, NAME_IntVector2, NAME_Int64Vector2, NAME_Int32Vector2);
}

bool LWCSerializeFromMismatchedTag(FUint32Vector2& Target, FName StructTag, FArchive& Ar)
{
	return ::LWCSerializerPrivate::SerializeFromMismatchedTag<FUint64Vector2>(
		Target, StructTag, Ar, NAME_UintVector2, NAME_Uint32Vector2, NAME_Uint64Vector2);
}

bool LWCSerializeFromMismatchedTag(FUint64Vector2& Target, FName StructTag, FArchive& Ar)
{
	return ::LWCSerializerPrivate::SerializeFromMismatchedTag<FUint32Vector2>(
		Target, StructTag, Ar, NAME_UintVector2, NAME_Uint64Vector2, NAME_Uint32Vector2);
}

bool LWCSerializeFromMismatchedTag(FInt32Vector& Target, FName StructTag, FArchive& Ar)
{
	return ::LWCSerializerPrivate::SerializeFromMismatchedTag<FInt64Vector>(
		Target, StructTag, Ar, NAME_IntVector, NAME_Int32Vector, NAME_Int64Vector);
}

bool LWCSerializeFromMismatchedTag(FInt64Vector& Target, FName StructTag, FArchive& Ar)
{
	return ::LWCSerializerPrivate::SerializeFromMismatchedTag<FInt32Vector>(
		Target, StructTag, Ar, NAME_IntVector, NAME_Int64Vector, NAME_Int32Vector);
}

bool LWCSerializeFromMismatchedTag(FUint32Vector& Target, FName StructTag, FArchive& Ar)
{
	return ::LWCSerializerPrivate::SerializeFromMismatchedTag<FUint64Vector>(
		Target, StructTag, Ar, NAME_UintVector, NAME_Uint32Vector, NAME_Uint64Vector);
}

bool LWCSerializeFromMismatchedTag(FUint64Vector& Target, FName StructTag, FArchive& Ar)
{
	return ::LWCSerializerPrivate::SerializeFromMismatchedTag<FUint32Vector>(
		Target, StructTag, Ar, NAME_UintVector, NAME_Uint64Vector, NAME_Uint32Vector);
}

bool LWCSerializeFromMismatchedTag(FInt32Vector4& Target, FName StructTag, FArchive& Ar)
{
	return ::LWCSerializerPrivate::SerializeFromMismatchedTag<FInt64Vector4>(
		Target, StructTag, Ar, NAME_IntVector4, NAME_Int32Vector4, NAME_Int64Vector4);
}

bool LWCSerializeFromMismatchedTag(FInt64Vector4& Target, FName StructTag, FArchive& Ar)
{
	return ::LWCSerializerPrivate::SerializeFromMismatchedTag<FInt32Vector4>(
		Target, StructTag, Ar, NAME_IntVector4, NAME_Int64Vector4, NAME_Int32Vector4);
}

bool LWCSerializeFromMismatchedTag(FUint32Vector4& Target, FName StructTag, FArchive& Ar)
{
	return ::LWCSerializerPrivate::SerializeFromMismatchedTag<FUint64Vector4>(
		Target, StructTag, Ar, NAME_UintVector4, NAME_Uint32Vector4, NAME_Uint64Vector4);
}

bool LWCSerializeFromMismatchedTag(FUint64Vector4& Target, FName StructTag, FArchive& Ar)
{
	return ::LWCSerializerPrivate::SerializeFromMismatchedTag<FUint32Vector4>(
		Target, StructTag, Ar, NAME_UintVector4, NAME_Uint64Vector4, NAME_Uint32Vector4);
}

bool LWCSerializeFromMismatchedTag(FMatrix44f& Target, FName StructTag, FArchive& Ar)
{
	return ::LWCSerializerPrivate::SerializeFromMismatchedTag<FMatrix44d>(
		Target, StructTag, Ar, NAME_Matrix, NAME_Matrix44f, NAME_Matrix44d);
}

bool LWCSerializeFromMismatchedTag(FMatrix44d& Target, FName StructTag, FArchive& Ar)
{
	return ::LWCSerializerPrivate::SerializeFromMismatchedTag<FMatrix44f>(
		Target, StructTag, Ar, NAME_Matrix, NAME_Matrix44d, NAME_Matrix44f);
}

bool LWCSerializeFromMismatchedTag(FPlane4f& Target, FName StructTag, FArchive& Ar)
{
	return ::LWCSerializerPrivate::SerializeFromMismatchedTag<FPlane4d>(
		Target, StructTag, Ar, NAME_Plane, NAME_Plane4f, NAME_Plane4d);
}

bool LWCSerializeFromMismatchedTag(FPlane4d& Target, FName StructTag, FArchive& Ar)
{
	return ::LWCSerializerPrivate::SerializeFromMismatchedTag<FPlane4f>(
		Target, StructTag, Ar, NAME_Plane, NAME_Plane4d, NAME_Plane4f);
}

bool LWCSerializeFromMismatchedTag(FQuat4f& Target, FName StructTag, FArchive& Ar)
{
	return ::LWCSerializerPrivate::SerializeFromMismatchedTag<FQuat4d>(
		Target, StructTag, Ar, NAME_Quat, NAME_Quat4f, NAME_Quat4d);
}

bool LWCSerializeFromMismatchedTag(FQuat4d& Target, FName StructTag, FArchive& Ar)
{
	return ::LWCSerializerPrivate::SerializeFromMismatchedTag<FQuat4f>(
		Target, StructTag, Ar, NAME_Quat, NAME_Quat4d, NAME_Quat4f);
}

bool LWCSerializeFromMismatchedTag(FRay3f& Target, FName StructTag, FArchive& Ar)
{
	return ::LWCSerializerPrivate::SerializeFromMismatchedTag<FRay3d>(
		Target, StructTag, Ar, NAME_Ray, NAME_Ray3f, NAME_Ray3d);
}

bool LWCSerializeFromMismatchedTag(FRay3d& Target, FName StructTag, FArchive& Ar)
{
	return ::LWCSerializerPrivate::SerializeFromMismatchedTag<FRay3f>(
		Target, StructTag, Ar, NAME_Ray, NAME_Ray3d, NAME_Ray3f);
}

bool LWCSerializeFromMismatchedTag(FRotator3f& Target, FName StructTag, FArchive& Ar)
{
	return ::LWCSerializerPrivate::SerializeFromMismatchedTag<FRotator3d>(
		Target, StructTag, Ar, NAME_Rotator, NAME_Rotator3f, NAME_Rotator3d);
}

bool LWCSerializeFromMismatchedTag(FRotator3d& Target, FName StructTag, FArchive& Ar)
{
	return ::LWCSerializerPrivate::SerializeFromMismatchedTag<FRotator3f>(
		Target, StructTag, Ar, NAME_Rotator, NAME_Rotator3d, NAME_Rotator3f);
}

bool LWCSerializeFromMismatchedTag(FSphere3f& Target, FName StructTag, FArchive& Ar)
{
	return ::LWCSerializerPrivate::SerializeFromMismatchedTag<FSphere3d>(
		Target, StructTag, Ar, NAME_Sphere, NAME_Sphere3f, NAME_Sphere3d);
}

bool LWCSerializeFromMismatchedTag(FSphere3d& Target, FName StructTag, FArchive& Ar)
{
	return ::LWCSerializerPrivate::SerializeFromMismatchedTag<FSphere3f>(
		Target, StructTag, Ar, NAME_Sphere, NAME_Sphere3d, NAME_Sphere3f);
}

bool LWCSerializeFromMismatchedTag(FVector2f& Target, FName StructTag, FArchive& Ar)
{
	return ::LWCSerializerPrivate::SerializeFromMismatchedTag<FVector2d>(
		Target, StructTag, Ar, NAME_Vector2D, NAME_Vector2f, NAME_Vector2d);
}

bool LWCSerializeFromMismatchedTag(FVector2d& Target, FName StructTag, FArchive& Ar)
{
	return ::LWCSerializerPrivate::SerializeFromMismatchedTag<FVector2f>(
		Target, StructTag, Ar, NAME_Vector2D, NAME_Vector2d, NAME_Vector2f);
}

// FBoxSphereBounds has no variant fast-path: it always falls back to per-property
// conversion (UseSerializeItem).
bool LWCSerializeFromMismatchedTag(FBoxSphereBounds3f& /*Target*/, FName /*StructTag*/, FArchive& /*Ar*/)
{
	return false;
}

bool LWCSerializeFromMismatchedTag(FBoxSphereBounds3d& /*Target*/, FName /*StructTag*/, FArchive& /*Ar*/)
{
	return false;
}

// FTransform needs a per-property conversion, so a same-named (NAME_Transform) tag falls
// back rather than taking the variant fast-path.
bool LWCSerializeFromMismatchedTag(FTransform3f& Target, FName StructTag, FArchive& Ar)
{
	// FTransform3f/d are immutable, but FTransform is not and needs a per-property conversion
	if (StructTag == NAME_Transform)
	{
		return false;
	}
	return ::LWCSerializerPrivate::SerializeFromMismatchedTag<FTransform3d>(
		Target, StructTag, Ar, NAME_Transform, NAME_Transform3f, NAME_Transform3d);
}

bool LWCSerializeFromMismatchedTag(FTransform3d& Target, FName StructTag, FArchive& Ar)
{
	// FTransform3f/d are immutable, but FTransform is not and needs a per-property conversion
	if (StructTag == NAME_Transform)
	{
		return false;
	}
	return ::LWCSerializerPrivate::SerializeFromMismatchedTag<FTransform3f>(
		Target, StructTag, Ar, NAME_Transform, NAME_Transform3d, NAME_Transform3f);
}

// FVector4 additionally upgrades a serialized Vector3 (X/Y/Z only) before falling back
// to the standard 4-component variant conversion.
template <typename VectorType>
static bool SerializeVector4FromVector3(VectorType& Target, FName StructTag, FArchive& Ar)
{
	// Only set X/Y/Z. W keeps its property-specific default rather than being trashed by a forced 0 or 1.
	if (StructTag == NAME_Vector3f)
	{
		FVector3f AsVec;
		Ar << AsVec;
		Target.X = static_cast<typename VectorType::FReal>(AsVec.X);
		Target.Y = static_cast<typename VectorType::FReal>(AsVec.Y);
		Target.Z = static_cast<typename VectorType::FReal>(AsVec.Z);
		return true;
	}
	else if (StructTag == NAME_Vector || StructTag == NAME_Vector3d)
	{
		// Vector relies on the FVector3d serializer to handle float/double based on archive version.
		FVector3d AsVec;
		Ar << AsVec;
		Target.X = static_cast<typename VectorType::FReal>(AsVec.X);
		Target.Y = static_cast<typename VectorType::FReal>(AsVec.Y);
		Target.Z = static_cast<typename VectorType::FReal>(AsVec.Z);
		return true;
	}
	return false;
}

bool LWCSerializeFromMismatchedTag(FVector4f& Target, FName StructTag, FArchive& Ar)
{
	if (SerializeVector4FromVector3(Target, StructTag, Ar))
	{
		return true;
	}
	return ::LWCSerializerPrivate::SerializeFromMismatchedTag<FVector4d>(
		Target, StructTag, Ar, NAME_Vector4, NAME_Vector4f, NAME_Vector4d);
}

bool LWCSerializeFromMismatchedTag(FVector4d& Target, FName StructTag, FArchive& Ar)
{
	if (SerializeVector4FromVector3(Target, StructTag, Ar))
	{
		return true;
	}
	return ::LWCSerializerPrivate::SerializeFromMismatchedTag<FVector4f>(
		Target, StructTag, Ar, NAME_Vector4, NAME_Vector4d, NAME_Vector4f);
}

} // namespace UE::Math
