// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.
#pragma once

#include "Containers/Array.h"
#include "Containers/Map.h"
#include "CoreTypes.h"
#include "Misc/VersePath.h"

class FArchive;

namespace UE::Core
{
/**
 * A blob of Verse paths that can be (de-)serialized and later turned into an array of path handles.
 * Intended to be used in conjunction with FVersePathBlob::FBuilder.
 *   Tool-side:
 *     FVersePathBlob::FBuilder -> (Build) -> FVersePathBlob -> (Serialize) -> <Serialized data>
 *   Runtime:
 *     <Serialized data> -> (Deserialize) -> FVersePathBlob -> (Commit) -> Verse path handles array
 */
class FVersePathBlob
{
public:
	class FBuilder;

	FVersePathBlob() = default;

	/**
	 * Creates strong handles to the paths in the blob and returns them in an array.
	 * The elements of the resulting array correspond to the paths added to the FBuilder, with indices matching
	 * the values returned by corresponding calls to FBuilder::Add.
	 * 
	 * Invariant: Index == Builder.Add(Path) --> Index < 0 || Builder.Build().Commit()[Index] == Path
	 * 
	 * @return An array of strong handles to paths in the blob
	 */
	[[nodiscard]]
	CORE_API TArray<FStrongVersePath> Commit() const;

	CORE_API FArchive& Serialize(FArchive& Ar);

	template<typename ArchiveT>
	friend auto operator <<(ArchiveT& Ar, FVersePathBlob& Blob)
		-> decltype(static_cast<ArchiveT&>(static_cast<FArchive&>(Ar)))
	{
		return static_cast<ArchiveT&>(Blob.Serialize(static_cast<FArchive&>(Ar)));
	}

	struct FData
	{
		struct FRange
		{
			int32 Index;
			int32 Length;
		};

		struct FHierarchyEntry
		{
			int32 Parent;
			int32 Nested;
			FRange ElementID;
		};

		TArray<FHierarchyEntry> HierarchyArray;
		TArray<int32> PublicToInternal;
		TArray<UTF8CHAR> StringData;
	};

private:
	FVersePathBlob(FData Data);
	FData Data;
};

/*
 * A helper class that collects a set of paths to include in a FVersePathBlob and can build a blob from the collected
 * set.
 */
class FVersePathBlob::FBuilder
{
public:
	/**
	 * Adds a path to the set of Verse paths to build into the blob and returns the index of the path in the resulting blob.
	 * If the same path was previously added to the builder, returns the existing index of the path.
	 *
	 * Invariant: Index == Builder.Add(Path) --> Index < 0 || Builder.Build().Commit()[Index] == Path
	 *
	 * @param Path: The Verse path to add to the blob.
	 * @return A negative value if Path is invalid; otherwise, the index that Path will occupy in the array returned by FVersePathBlob::Commit.
	 */
	CORE_API int32 Add(FStrongVersePath Path);

	/**
	 * Resets the builder to an empty set.
	 * Previous calls to Add are undone, and indices previously returned by Add are invalidated.
	 * 
	 * @param [optional] Reserved: The number of paths for which to reserve space for future calls to Add
	 */
	void Reset(int32 Reserved = 0)
	{
		Paths.Empty(Reserved);
		Map.Empty(Reserved);
	}

	/**
	 * Builds a FVersePathBlob.
	 * 
	 * @return A FVersePathBlob containing all the paths previously selected by Add.
	 */
	[[nodiscard]]
	CORE_API FVersePathBlob Build() const;

private:
	TArray<FStrongVersePath> Paths;
	TMap<FWeakVersePath, const int32> Map;
};
}