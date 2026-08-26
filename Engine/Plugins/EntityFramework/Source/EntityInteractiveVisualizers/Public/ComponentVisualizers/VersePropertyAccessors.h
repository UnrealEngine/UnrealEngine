// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"
#include "ScopedTransaction.h"
#include "UObject/UnrealType.h"

namespace UE::InteractiveVisualizers::Entity
{

/**
 * Names one property of a verse class and finds it through UE reflection, so a manipulator or visualizer can
 * drive data.
 *
 * Subclasses add the typed read, and the write where one is needed.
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

/**
 * A `float` or `?float` verse property.
 *
 * Writing bypasses verse::TPtr::Set, which normally raises the change notification, so PropertyAccessUtil
 * raises it instead.
 */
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

	/** Puts an optional property back to holding nothing. False unless it resolves to an optional. */
	ENTITYINTERACTIVEVISUALIZERS_API bool WriteUnset(UObject& Object, EPropertyChangeType::Type ChangeType) const;

private:
	/** An FDoubleProperty, or an FOptionalProperty wrapping one. Null when the class carries neither. */
	FProperty* Resolve(const UObject& Object) const;
};

/** A `vector3` verse property, converted from verse's left-up-forward axes to UE's. */
class FVerseVectorAccessor : public FVersePropertyAccessor
{
public:
	using FVersePropertyAccessor::FVersePropertyAccessor;

	ENTITYINTERACTIVEVISUALIZERS_API TOptional<FVector> Read(const UObject& Object) const;

	/** False when it could not be resolved on this class. */
	ENTITYINTERACTIVEVISUALIZERS_API bool Write(UObject& Object, const FVector& NewValue,
		EPropertyChangeType::Type ChangeType) const;
};

/** An `int` verse property. */
class FVerseIntegerAccessor : public FVersePropertyAccessor
{
public:
	using FVersePropertyAccessor::FVersePropertyAccessor;

	ENTITYINTERACTIVEVISUALIZERS_API TOptional<int64> Read(const UObject& Object) const;

	/** False when it could not be resolved on this class. */
	ENTITYINTERACTIVEVISUALIZERS_API bool Write(UObject& Object, int64 NewValue, EPropertyChangeType::Type ChangeType) const;
};

/** A `logic` verse property. */
class FVerseBoolAccessor : public FVersePropertyAccessor
{
public:
	using FVersePropertyAccessor::FVersePropertyAccessor;

	ENTITYINTERACTIVEVISUALIZERS_API TOptional<bool> Read(const UObject& Object) const;

	/** False when it could not be resolved on this class. */
	ENTITYINTERACTIVEVISUALIZERS_API bool Write(UObject& Object, bool NewValue, EPropertyChangeType::Type ChangeType) const;
};

/**
 * Transacted write of one verse property, for a handle that acts on click rather than dragging.
 *
 * The change type is fixed because a click is always a finished edit; only a drag has an interactive phase.
 * Opening the transaction before Modify is what undo needs, and a write that resolves nothing cancels rather
 * than leaving an empty entry behind.
 */
template <typename TAccessor, typename TValue>
bool SetVersePropertyTransacted(UObject& Object, const TAccessor& Property, const TValue& NewValue,
	const FText& TransactionLabel)
{
	FScopedTransaction Transaction(TransactionLabel);
	Object.Modify();

	if (!Property.Write(Object, NewValue, EPropertyChangeType::ValueSet))
	{
		Transaction.Cancel();
		return false;
	}

	return true;
}

} // namespace UE::InteractiveVisualizers::Entity
