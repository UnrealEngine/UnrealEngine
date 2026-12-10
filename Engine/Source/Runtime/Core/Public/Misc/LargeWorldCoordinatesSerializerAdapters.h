// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "CoreTypes.h"
#include "Math/MathFwd.h"
#include "Serialization/StructuredArchiveFwd.h"
#include "UObject/NameTypes.h"

class FArchive;

// Out-of-line "serialize from mismatched tag" (LWC) adapters for the core math types.  They
// are declared out-of-line so that their include dependencies are not pulled in with the types.
namespace UE::Math
{
	// FVector3f / FVector3d are the only core types on the structured (FSlot) dispatch branch.
	CORE_API bool LWCSerializeFromMismatchedTag(FVector3f& Target, FName StructTag, FStructuredArchiveSlot Slot);
	CORE_API bool LWCSerializeFromMismatchedTag(FVector3d& Target, FName StructTag, FStructuredArchiveSlot Slot);

	// All other core math types dispatch through the FArchive branch.
	CORE_API bool LWCSerializeFromMismatchedTag(FBox3f& Target, FName StructTag, FArchive& Ar);
	CORE_API bool LWCSerializeFromMismatchedTag(FBox3d& Target, FName StructTag, FArchive& Ar);

	CORE_API bool LWCSerializeFromMismatchedTag(FBox2f& Target, FName StructTag, FArchive& Ar);
	CORE_API bool LWCSerializeFromMismatchedTag(FBox2d& Target, FName StructTag, FArchive& Ar);

	CORE_API bool LWCSerializeFromMismatchedTag(FBoxSphereBounds3f& Target, FName StructTag, FArchive& Ar);
	CORE_API bool LWCSerializeFromMismatchedTag(FBoxSphereBounds3d& Target, FName StructTag, FArchive& Ar);

	CORE_API bool LWCSerializeFromMismatchedTag(FInt32Point& Target, FName StructTag, FArchive& Ar);
	CORE_API bool LWCSerializeFromMismatchedTag(FInt64Point& Target, FName StructTag, FArchive& Ar);
	CORE_API bool LWCSerializeFromMismatchedTag(FUint32Point& Target, FName StructTag, FArchive& Ar);
	CORE_API bool LWCSerializeFromMismatchedTag(FUint64Point& Target, FName StructTag, FArchive& Ar);

	CORE_API bool LWCSerializeFromMismatchedTag(FInt32Vector2& Target, FName StructTag, FArchive& Ar);
	CORE_API bool LWCSerializeFromMismatchedTag(FInt64Vector2& Target, FName StructTag, FArchive& Ar);
	CORE_API bool LWCSerializeFromMismatchedTag(FUint32Vector2& Target, FName StructTag, FArchive& Ar);
	CORE_API bool LWCSerializeFromMismatchedTag(FUint64Vector2& Target, FName StructTag, FArchive& Ar);

	CORE_API bool LWCSerializeFromMismatchedTag(FInt32Vector3& Target, FName StructTag, FArchive& Ar);
	CORE_API bool LWCSerializeFromMismatchedTag(FInt64Vector3& Target, FName StructTag, FArchive& Ar);
	CORE_API bool LWCSerializeFromMismatchedTag(FUint32Vector3& Target, FName StructTag, FArchive& Ar);
	CORE_API bool LWCSerializeFromMismatchedTag(FUint64Vector3& Target, FName StructTag, FArchive& Ar);

	CORE_API bool LWCSerializeFromMismatchedTag(FInt32Vector4& Target, FName StructTag, FArchive& Ar);
	CORE_API bool LWCSerializeFromMismatchedTag(FInt64Vector4& Target, FName StructTag, FArchive& Ar);
	CORE_API bool LWCSerializeFromMismatchedTag(FUint32Vector4& Target, FName StructTag, FArchive& Ar);
	CORE_API bool LWCSerializeFromMismatchedTag(FUint64Vector4& Target, FName StructTag, FArchive& Ar);

	CORE_API bool LWCSerializeFromMismatchedTag(FMatrix44f& Target, FName StructTag, FArchive& Ar);
	CORE_API bool LWCSerializeFromMismatchedTag(FMatrix44d& Target, FName StructTag, FArchive& Ar);

	CORE_API bool LWCSerializeFromMismatchedTag(FPlane4f& Target, FName StructTag, FArchive& Ar);
	CORE_API bool LWCSerializeFromMismatchedTag(FPlane4d& Target, FName StructTag, FArchive& Ar);

	CORE_API bool LWCSerializeFromMismatchedTag(FQuat4f& Target, FName StructTag, FArchive& Ar);
	CORE_API bool LWCSerializeFromMismatchedTag(FQuat4d& Target, FName StructTag, FArchive& Ar);

	CORE_API bool LWCSerializeFromMismatchedTag(FRay3f& Target, FName StructTag, FArchive& Ar);
	CORE_API bool LWCSerializeFromMismatchedTag(FRay3d& Target, FName StructTag, FArchive& Ar);

	CORE_API bool LWCSerializeFromMismatchedTag(FRotator3f& Target, FName StructTag, FArchive& Ar);
	CORE_API bool LWCSerializeFromMismatchedTag(FRotator3d& Target, FName StructTag, FArchive& Ar);

	CORE_API bool LWCSerializeFromMismatchedTag(FSphere3f& Target, FName StructTag, FArchive& Ar);
	CORE_API bool LWCSerializeFromMismatchedTag(FSphere3d& Target, FName StructTag, FArchive& Ar);

	CORE_API bool LWCSerializeFromMismatchedTag(FTransform3f& Target, FName StructTag, FArchive& Ar);
	CORE_API bool LWCSerializeFromMismatchedTag(FTransform3d& Target, FName StructTag, FArchive& Ar);

	CORE_API bool LWCSerializeFromMismatchedTag(FVector2f& Target, FName StructTag, FArchive& Ar);
	CORE_API bool LWCSerializeFromMismatchedTag(FVector2d& Target, FName StructTag, FArchive& Ar);

	CORE_API bool LWCSerializeFromMismatchedTag(FVector4f& Target, FName StructTag, FArchive& Ar);
	CORE_API bool LWCSerializeFromMismatchedTag(FVector4d& Target, FName StructTag, FArchive& Ar);
}
