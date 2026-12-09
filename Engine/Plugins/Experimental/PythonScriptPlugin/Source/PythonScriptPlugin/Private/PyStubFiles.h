// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Containers/Array.h"
#include "Containers/ArrayView.h"
#include "Containers/StringView.h"
#include "Containers/UnrealString.h"
#include "CoreTypes.h"

#if WITH_PYTHON

/**
 * Where the top-level parts of the generated unreal.py stub contents are, so that a stub too large for text editors
 * and IDE language servers can be saved as several part modules plus a thin unreal.py that star-imports them.
 */
struct FPyStubFileLayout
{
	/** A module-level definition (a class or a function) of the stub. */
	struct FDefinition
	{
		/** Name the definition binds in the module. */
		FString Name;

		/** Index one past the end of the definition. Its text starts where the previous definition (or the header) ends. */
		int32 EndIndex = 0;
	};

	/** The contents before this index are the imports and type variables that every file of a split stub repeats. */
	int32 HeaderEndIndex = 0;

	/** The definitions in file order. Text between the last definition and AdditionalCodeStartIndex belongs to the last definition. */
	TArray<FDefinition> Definitions;

	/** The contents from this index on are the hand-written code of the unreal_<module>.py files, which runs in the unreal module itself. */
	int32 AdditionalCodeStartIndex = 0;
};

/** A file of the generated stub. */
struct FPyStubFile
{
	/** Filename, without a directory. */
	FString Filename;

	FString Contents;
};

namespace UE::Python::StubFiles
{
	/** The main stub module, which a split stub reduces to imports of its part modules. */
	inline constexpr FStringView MainFilename = TEXTVIEW("unreal.py");

	/**
	 * Filename prefix of the part modules of a split stub (_unreal_stub_000.py, ...). It must not name any module on
	 * the Python path, such as the plugin's _unreal.py and unreal_core.py, or the unreal_<module>.py additional code files.
	 */
	inline constexpr FStringView PartFilenamePrefix = TEXTVIEW("_unreal_stub_");

	/** @return The size of InContents once saved by PyGenUtil::SaveGeneratedTextFile (UTF-8 with a byte order mark). */
	int64 GetSavedFileSize(FStringView InContents);

	/**
	 * Lay out the stub as its files: just unreal.py holding InContents unchanged if that fits in InMaxFileSizeBytes (or
	 * InMaxFileSizeBytes <= 0), else a thin unreal.py that imports part modules each holding as many whole definitions as fit.
	 * A definition larger than the limit on its own gets a part to itself, with a warning.
	 * @return The files, unreal.py first.
	 */
	TArray<FPyStubFile> BuildStubFiles(FStringView InContents, const FPyStubFileLayout& InLayout, int64 InMaxFileSizeBytes);

	/**
	 * Save the files of the stub to InDirectory, unreal.py last, then delete any part module a previous, larger generation left
	 * there. If a file fails to save, unreal.py and every part module in InDirectory are deleted instead.
	 * @param OutFilenames Receives the absolute filenames of the stub files, unreal.py first.
	 * @return True if every file was saved.
	 */
	bool SaveStubFiles(const FString& InDirectory, TConstArrayView<FPyStubFile> InStubFiles, TArray<FString>& OutFilenames);

	/** Delete the part modules in InDirectory whose filenames (without a directory) are not in InFilenamesToKeep. */
	void DeleteStalePartFiles(const FString& InDirectory, TConstArrayView<FString> InFilenamesToKeep);
}

#endif	// WITH_PYTHON
