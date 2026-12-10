// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Containers/AnsiString.h"
#include "Containers/Array.h"
#include "Containers/ArrayView.h"
#include "Containers/Map.h"
#include "CoreTypes.h"

class FArchive;
class FProperty;
class UClass;
class UVerseClass;
class UVerseStruct;

namespace VersePredictsNet
{
	/**
	 * The replicated <predicts> vars of one Verse class in a fixed order: the root class's vars first, each class's vars sorted
	 * by name, extern vars left out, then native fields included in full state, then native fields sent only when marked, each set sorted by name.
	 * A var's wire index is its position + 1; 0 is never a valid index.
	 */
	struct FClassFieldLayout
	{
		static constexpr uint32 InvalidIndex = 0;

		TArray<FAnsiString> FieldNames;
		/** A hash of each var's property type, in FieldNames order, so an end whose var changed type can tell. */
		TArray<uint32> FieldTypeHashes;
		TMap<FAnsiString, uint32> IndexByName;
		/** The remaining native fields travel only when marked, not on join, re-entry or a full resend. */
		int32 NumFullStateFields = 0;

		TConstArrayView<FAnsiString> FullStateFieldNames() const
		{
			return MakeArrayView(FieldNames.GetData(), NumFullStateFields);
		}

		/** The wire index of VarKey, or InvalidIndex if the class has no such replicated var. */
		uint32 FindIndex(const FAnsiString& VarKey) const
		{
			const uint32* Index = IndexByName.Find(VarKey);
			return Index ? *Index : InvalidIndex;
		}

		/** The var at a wire index, or nullptr for InvalidIndex and indices past the layout. */
		const FAnsiString* FindName(uint32 Index) const
		{
			return (Index != InvalidIndex && Index <= static_cast<uint32>(FieldNames.Num())) ? &FieldNames[Index - 1] : nullptr;
		}
	};

	/**
	 * Client: a class's layout as the server sent it, matched by name and type against this client's class.
	 * The layouts differ when the two ends run different versions of the class, such as during a live edit.
	 */
	struct FReceivedFieldLayout
	{
		/** This client's var for each server wire index (position + 1); empty where the client has no var of that name and type. */
		TArray<FAnsiString> FieldNames;

		/** The client var a server wire index names, or nullptr when the client can't take that field. */
		const FAnsiString* FindName(uint32 Index) const
		{
			const FAnsiString* Name = (Index != FClassFieldLayout::InvalidIndex && Index <= static_cast<uint32>(FieldNames.Num())) ? &FieldNames[Index - 1] : nullptr;
			return (Name && !Name->IsEmpty()) ? Name : nullptr;
		}
	};

	struct FStructField
	{
		FAnsiString MemberName;
		FProperty* Property = nullptr;
	};

	/** The cached layout of Class. Game thread only. */
	const FClassFieldLayout& GetClassFieldLayout(const UVerseClass& Class);

	/** Members sorted by name, like FClassFieldLayout. Values carry no names; the field's type hash uses this same order. Game thread only. */
	TConstArrayView<FStructField> GetStructFieldLayout(const UVerseStruct& Struct);

	/** The layout the server indexes Class's fields by on the wire: GetClassFieldLayout, unless Verse.Predicts.Debug.FieldLayoutSkew reorders it (not in Shipping). Game thread only. */
	const FClassFieldLayout& GetServerWireFieldLayout(const UVerseClass& Class);

	/** Server: writes Class's wire layout, for the client to match against its own. A null Class writes an empty layout. */
	void SaveFieldLayout(FArchive& Ar, const UVerseClass* Class);

	/** Client: reads a layout SaveFieldLayout wrote and matches it against ClientClass, logging a warning for each field this client can't take. */
	FReceivedFieldLayout LoadFieldLayout(FArchive& Ar, const UClass* ClientClass);

	/** Drops every cached layout, for classes and structs that were reinstanced or unloaded. Game thread only. */
	void ResetFieldLayouts();

	/** Drops the cached layouts of classes and structs that no longer exist, after a garbage collection. Game thread only. */
	void PruneFieldLayouts();
}
