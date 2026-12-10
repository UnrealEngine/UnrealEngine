// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Containers/Array.h"
#include "Containers/ArrayView.h"
#include "Containers/Map.h"
#include "UObject/NameTypes.h"
#include "UObject/ObjectResource.h"

#if UE_INTERNAL_UNIVERSAL_PLACEHOLDERS

#define UE_API JSONOBJECTGRAPH_API

class FLinkerLoad;
class FStructOnScope;
class UObject;
class UScriptStruct;

namespace UE
{

/**
 * A native layout is a reflected struct for what an export holds after its tagged
 * properties, for a process that does not have the class that wrote it. Its properties are
 * what the bytes hold and its Serialize(FArchive&) reads and writes them.
 *
 * A layout is declared for the exports it may read (FNativeLayoutDeclaration). The layouts
 * declared for an export are tried on it, and its layout is the one that reads it to its
 * end, when exactly one does. Anything else prints as bytes that were not read.
 *
 * A layout:
 * - is a USTRUCT with WithSerializer, whose Serialize reads and writes the same bytes;
 * - sets the error of the archive, or returns false, for bytes that are not its own, and
 *   checks a count against the bytes that are left before it allocates for it;
 * - finds the export it reads in FUObjectThreadContext::Get().GetSerializeContext()->SerializedObject;
 * - derives from the layout of the class its class derives from, and calls its Serialize first;
 * - calls the code the class itself serializes with, where this process has it.
 */

/** A layout, and the exports it reads. */
struct FNativeLayoutDeclaration
{
	const UScriptStruct* Layout = nullptr;

	/** When not none: only the exports whose outer has a property of this name. */
	FName OuterProperty;

	/** When not none: only the exports that have a property of this name. */
	FName Property;

	static FNativeLayoutDeclaration EveryExport(const UScriptStruct* Layout) { return { Layout }; }
	static FNativeLayoutDeclaration ExportsInside(const UScriptStruct* Layout, FName OuterProperty) { return { Layout, OuterProperty }; }
	static FNativeLayoutDeclaration ExportsWith(const UScriptStruct* Layout, FName Property) { return { Layout, FName(), Property }; }
};

/**
 * The tables of a package as a program that changes it has them. They may grow while the
 * reader lives, and have to outlive it.
 */
struct FNativeLayoutTables
{
	const TArray<FNameEntryId>& Names;
	/** The object of each import. */
	const TArray<UObject*>& Imports;
	const TArray<FObjectExport>& Exports;
	/** By the index of an export: what it holds after its tagged properties, where that is no longer what the file holds. */
	const TMap<int32, TArray64<uint8>>& BytesAfterProperties;
};

namespace Private { class FNativeLayoutArchive; }

/**
 * Reads what the exports of a loaded package hold into native layouts: names, objects and
 * versions are the package's. It is the reader of its linker for as long as it lives.
 */
class FNativeLayoutReader
{
public:
	/** Layouts has to outlive the reader. */
	UE_API explicit FNativeLayoutReader(FLinkerLoad& InLinker, TConstArrayView<FNativeLayoutDeclaration> InLayouts = {});
	/** Reads from Tables what the other constructor reads from the linker. */
	UE_API FNativeLayoutReader(FLinkerLoad& InLinker, TConstArrayView<FNativeLayoutDeclaration> InLayouts, const FNativeLayoutTables& Tables);
	UE_API ~FNativeLayoutReader();

	/** The reader of the linker, or null. */
	UE_API static FNativeLayoutReader* Find(const FLinkerLoad* Linker);

	/**
	 * The object of every import of the linker, resolving those nothing loaded refers to. To be
	 * called once the exports are loaded and before EndLoad, which dissociates the imports.
	 */
	UE_API static TArray<UObject*> ResolveImports(FLinkerLoad& Linker);

	/** Reads imports from what ResolveImports returns now. */
	UE_API void BindImports();

	/** What the export of Object holds before and after its tagged properties; false when Object is not an export of the package. */
	UE_API bool GetExportBytes(const UObject* Object, TConstArrayView64<uint8>& OutBeforeProperties, TConstArrayView64<uint8>& OutAfterProperties);

	/**
	 * Reads Bytes, what Export holds after its tagged properties, into the one layout declared
	 * for it that reads them to their end. OutInstance is then of that layout. False when none
	 * does, or more than one.
	 */
	UE_API bool ReadExport(TConstArrayView64<uint8> Bytes, UObject* Export, FStructOnScope& OutInstance);

private:
	friend class Private::FNativeLayoutArchive;

	/** The name at an index of the name table; false when there is none. */
	bool FindName(int32 NameIndex, FNameEntryId& OutName) const;

	/** Whether a package index is null or names an import or an export of the tables. */
	bool HasIndex(FPackageIndex Index) const;

	/** The object a package index names, or null. */
	UObject* FindObject(FPackageIndex Index) const;

	void LoadExportBytes();

	FLinkerLoad& Linker;
	TConstArrayView<FNativeLayoutDeclaration> Layouts;
	// What BindImports resolved.
	TArray<UObject*> BoundImports;
	// The tables names and objects are read from: the linker's and BoundImports, or those of a program.
	const TArray<FNameEntryId>& Names;
	const TArray<UObject*>& Imports;
	const TArray<FObjectExport>& Exports;
	const TMap<int32, TArray64<uint8>>* BytesAfterProperties = nullptr;
	// The bytes of every export, from ExportBytesOffset in the file.
	TArray64<uint8> ExportBytes;
	int64 ExportBytesOffset = INDEX_NONE;
};

} // UE

#undef UE_API

#endif // UE_INTERNAL_UNIVERSAL_PLACEHOLDERS
