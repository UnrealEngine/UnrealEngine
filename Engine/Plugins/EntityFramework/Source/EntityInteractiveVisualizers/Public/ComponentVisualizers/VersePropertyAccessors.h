// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "CoreMinimal.h"
#include "UObject/UnrealType.h"

namespace UE::InteractiveVisualizers::Entity
{

/**
 * Names one property of a verse class and finds it through UE reflection, so a manipulator or visualizer can
 * drive data.
 *
 * Subclasses add the typed read, and the write where one is needed. Writing bypasses verse::TPtr::Set,
 * which normally raises the change notification, so PropertyAccessUtil raises it instead.
 */
class FVersePropertyAccessor
{
public:
	/** VersePropertyName is the verse-side spelling, e.g. TEXT("WheelRadius"). */
	ENTITYINTERACTIVEVISUALIZERS_API explicit FVersePropertyAccessor(FStringView VersePropertyName);

protected:
	/** Null when the class carries no such property. The caller decides whether its type is the expected one. */
	ENTITYINTERACTIVEVISUALIZERS_API FProperty* FindProperty(const UObject& Object) const;

private:
	/** Mangled from the verse-side spelling. */
	const FName PropertyName;
};

/** A `float` or `?float` verse property. */
class FVerseScalarAccessor : public FVersePropertyAccessor
{
public:
	using FVersePropertyAccessor::FVersePropertyAccessor;

	/** Unset when the class carries no such scalar, or it is an optional holding nothing. */
	ENTITYINTERACTIVEVISUALIZERS_API TOptional<double> Read(const UObject& Object) const;

	/** Tells apart the two cases Read folds together: the class carries the scalar, whatever it holds. */
	ENTITYINTERACTIVEVISUALIZERS_API bool IsResolved(const UObject& Object) const;

	/** An optional property is always written set. False when it could not be resolved on this class. */
	ENTITYINTERACTIVEVISUALIZERS_API bool Write(UObject& Object, double NewValue, EPropertyChangeType::Type ChangeType) const;

	/** Takes an override off, back to holding nothing. False when the declaration is not an optional. */
	ENTITYINTERACTIVEVISUALIZERS_API bool Clear(UObject& Object, EPropertyChangeType::Type ChangeType) const;
};

/** How a verse vector3 maps to UE. */
enum class EVerseVectorConvention : uint8
{
	/** Positions and directions: VerseSpatialMath::ToFVector. */
	Vector,

	/** Rotation axes, sign flipped for UE's left-handed rule: VerseSpatialMath::ToAxisFVector. */
	Axis
};

/** A `vector3` or `?vector3` verse property, converted from verse's left-up-forward axes to UE's. */
class FVerseVectorAccessor : public FVersePropertyAccessor
{
public:
	ENTITYINTERACTIVEVISUALIZERS_API explicit FVerseVectorAccessor(FStringView VersePropertyName, EVerseVectorConvention InConvention = EVerseVectorConvention::Vector);

	/** Unset when the class carries no such vector, or it is an optional holding nothing. */
	ENTITYINTERACTIVEVISUALIZERS_API TOptional<FVector> Read(const UObject& Object) const;

	/** Tells apart the two cases Read folds together: the class carries the vector, whatever it holds. */
	ENTITYINTERACTIVEVISUALIZERS_API bool IsResolved(const UObject& Object) const;

	/** An optional property is always written set. False when it could not be resolved on this class. */
	ENTITYINTERACTIVEVISUALIZERS_API bool Write(UObject& Object, const FVector& NewValue,
		EPropertyChangeType::Type ChangeType) const;

	/** Takes an override off, back to holding nothing. False when the declaration is not an optional. */
	ENTITYINTERACTIVEVISUALIZERS_API bool Clear(UObject& Object, EPropertyChangeType::Type ChangeType) const;

private:
	EVerseVectorConvention Convention = EVerseVectorConvention::Vector;
};

/** An `int` or `?int` verse property. */
class FVerseIntegerAccessor : public FVersePropertyAccessor
{
public:
	using FVersePropertyAccessor::FVersePropertyAccessor;

	/** Unset when the class carries no such integer, or it is an optional holding nothing. */
	ENTITYINTERACTIVEVISUALIZERS_API TOptional<int64> Read(const UObject& Object) const;

	/** Tells apart the two cases Read folds together: the class carries the integer, whatever it holds. */
	ENTITYINTERACTIVEVISUALIZERS_API bool IsResolved(const UObject& Object) const;

	/** An optional property is always written set. False when it could not be resolved on this class. */
	ENTITYINTERACTIVEVISUALIZERS_API bool Write(UObject& Object, int64 NewValue, EPropertyChangeType::Type ChangeType) const;

	/** Takes an override off, back to holding nothing. False when the declaration is not an optional. */
	ENTITYINTERACTIVEVISUALIZERS_API bool Clear(UObject& Object, EPropertyChangeType::Type ChangeType) const;
};

/** A `logic` or `?logic` verse property. */
class FVerseBoolAccessor : public FVersePropertyAccessor
{
public:
	using FVersePropertyAccessor::FVersePropertyAccessor;

	/** Unset when the class carries no such logic, or it is an optional holding nothing. */
	ENTITYINTERACTIVEVISUALIZERS_API TOptional<bool> Read(const UObject& Object) const;

	/** Tells apart the two cases Read folds together: the class carries the logic, whatever it holds. */
	ENTITYINTERACTIVEVISUALIZERS_API bool IsResolved(const UObject& Object) const;

	/** An optional property is always written set. False when it could not be resolved on this class. */
	ENTITYINTERACTIVEVISUALIZERS_API bool Write(UObject& Object, bool NewValue, EPropertyChangeType::Type ChangeType) const;

	/** Takes an override off, back to holding nothing. False when the declaration is not an optional. */
	ENTITYINTERACTIVEVISUALIZERS_API bool Clear(UObject& Object, EPropertyChangeType::Type ChangeType) const;
};

} // namespace UE::InteractiveVisualizers::Entity
