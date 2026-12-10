// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

/*-----------------------------------------------------------------------------
	FPropertyTag.
-----------------------------------------------------------------------------*/

#pragma once

#include "CoreTypes.h"
#include "Misc/Guid.h"
#include "Serialization/StructuredArchive.h"
#include "UObject/NameTypes.h"
#include "UObject/PropertyTypeName.h"

enum class EOverriddenPropertyOperation : uint8;
class FArchive;
class FProperty;

/**
 * Used by the tag to describe how the property was serialized.
 */
enum class EPropertyTagSerializeType : uint8
{
	/** Tag was loaded from an older version or has not yet been saved. */
	Unknown,
	/** Serialization of the property value was skipped. Tag has no value. */
	Skipped,
	/** Serialized with tagged property serialization. */
	Property,
	/** Serialized with binary or native serialization. */
	BinaryOrNative,
};

/**
 *  A tag describing a class property, to aid in serialization.
 */
struct FPropertyTag
{
private:
	FProperty* Prop = nullptr; // Transient
	UE::FPropertyTypeName TypeName;

public:
	FName	Type;		// Type of property
	FName	Name;		// Name of property.
	int32	Size = 0;   // Property size.
	int32	ArrayIndex = INDEX_NONE; // Index if an array; else 0.
	int64	SizeOffset = INDEX_NONE; // location in stream of tag size member
	FGuid	PropertyGuid;
	uint8	HasPropertyGuid = 0;
	uint8	BoolVal = 0;// a boolean property's value (never need to serialize data for bool properties except here)
	EPropertyTagSerializeType SerializeType = EPropertyTagSerializeType::Unknown;
	EOverriddenPropertyOperation OverrideOperation; // Overridable serialization state reconstruction 
	bool	bExperimentalOverridableLogic = false; // Remember if property had CPF_ExperimentalOverridableLogic when saved
	TOptional<bool>	bExperimentalExternalObjects; // Remember if property had CPF_ExperimentalOverridableLogic|CPF_ExperimentalExternalObjects when saved and the object enabled serialization of external objects for that property

	/** The property tag flags byte saved to a binary archive by operator<<. */
	uint8 SavedTagFlags = 0;
	/** The serialize type observed when the associated property is saved by SerializeTaggedProperty. */
	EPropertyTagSerializeType SavedSerializeType = EPropertyTagSerializeType::Unknown;

	// Constructors.
	FPropertyTag();
	UE_INTERNAL COREUOBJECT_API FPropertyTag(FProperty* Property, int32 InIndex, uint8* Value);

	inline FProperty* GetProperty() const
	{
		return Prop;
	}

	void SetProperty(FProperty* Property);
	void SetPropertyGuid(const FGuid& InPropertyGuid);

	inline UE::FPropertyTypeName GetType() const { return TypeName; }
	void SetType(UE::FPropertyTypeName TypeName);

	// Serializer.
	friend void operator<<(FStructuredArchive::FSlot Slot, FPropertyTag& Tag);

	// Property serializer.
	UE_INTERNAL void SerializeTaggedProperty(FStructuredArchive::FSlot Slot, FProperty* Property, uint8* Value, const uint8* Defaults) const;

	/**
	 * Rewrites previously serialized size and flags for a tag serialized with operator<<.
	 *
	 * Expected usage is Ar << Tag, then Tag.SerializeTaggedProperty(...), then Tag.UpdateSavedTag(Ar).
	 */
	UE_INTERNAL void UpdateSavedTag(FArchive& Ar);

private:
	friend void LoadPropertyTagNoFullType(FStructuredArchive::FSlot Slot, FPropertyTag& Tag);
	friend void SerializePropertyTagAsText(FStructuredArchive::FSlot Slot, FPropertyTag& Tag);
};

struct UE_INTERNAL FPropertyTagScope
{
	FPropertyTagScope(const FArchive& Archive, const FPropertyTag* CurrentPropertyTag)
	: StateToRestore(State)
	{
		State.CurrentArchive = &Archive;
		State.CurrentPropertyTag = CurrentPropertyTag;
		State.ObservedSerializeType = EPropertyTagSerializeType::Unknown;
	}

	~FPropertyTagScope()
	{
		State = StateToRestore;
	}

	inline static const FPropertyTag* GetCurrentPropertyTag()
	{
		return State.CurrentPropertyTag;
	}

	inline static void NotifySerializeType(const FArchive& Ar, EPropertyTagSerializeType SerializeType)
	{
		// BinaryOrNative takes precedence over Property when merging types from multiple serialize operations.
		if (State.CurrentArchive == &Ar && State.CurrentPropertyTag &&
			State.ObservedSerializeType != EPropertyTagSerializeType::BinaryOrNative)
		{
			State.ObservedSerializeType = SerializeType;
		}
	}

	inline static EPropertyTagSerializeType GetObservedSerializeType()
	{
		return State.ObservedSerializeType;
	}

private:
	struct FState
	{
		const FArchive* CurrentArchive = nullptr;
		const FPropertyTag* CurrentPropertyTag = nullptr;
		EPropertyTagSerializeType ObservedSerializeType = EPropertyTagSerializeType::Unknown;
	};
	FState StateToRestore;

	static thread_local FState State;
};
