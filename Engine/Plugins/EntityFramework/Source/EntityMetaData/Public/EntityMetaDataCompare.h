// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Containers/Array.h"
#include "Containers/UnrealString.h"
#include "CoreTypes.h"
#include "Math/UnrealMathUtility.h"
#include "UObject/SoftObjectPath.h"

#define UE_API ENTITYMETADATA_API

namespace UE::EntityMetaData
{
	class FEntityMetaDataStore;

	enum class EEntityMetaDataDiffKind : uint8
	{
		/** The entity is in the read store only. */
		OnlyRead,
		/** The entity is in the loaded store only. */
		OnlyLoaded,
		Parent,
		Package,
		Class,
		Flags,
		/** Not the same number of values of a struct. */
		StructCount,
		/** A field of a metadata struct differs. */
		StructValue,
	};

	UE_API const TCHAR* LexToString(EEntityMetaDataDiffKind Kind);

	/** One difference between two stores, on one entity. */
	struct FEntityMetaDataDiff
	{
		EEntityMetaDataDiffKind Kind = EEntityMetaDataDiffKind::OnlyRead;
		FSoftObjectPath EntityPath;
		/** What differs, with both values: "<Struct>.<Field>: read <Value>, loaded <Value>" for metadata values. */
		FString Detail;
	};

	struct FCompareOptions
	{
		/** Absolute tolerance on float and double fields, including in structs and arrays; maps and sets compare exactly. Transforms and quaternions compare through their Equals. */
		double Tolerance = UE_KINDA_SMALL_NUMBER;
	};

	/**
	 * Compares the metadata read from package headers with the metadata gathered from the same packages once loaded: entities
	 * matched by path, then per entity its parent, package, class, flags, and its metadata matched per struct in order and
	 * compared field by field. Object references compare by path, so a reference the read left unresolved differs from the
	 * loaded object. Diffs are sorted by entity path, then kind.
	 */
	UE_API void CompareStores(const FEntityMetaDataStore& Read, const FEntityMetaDataStore& Loaded, const FCompareOptions& Options, TArray<FEntityMetaDataDiff>& OutDiffs);
}

#undef UE_API
