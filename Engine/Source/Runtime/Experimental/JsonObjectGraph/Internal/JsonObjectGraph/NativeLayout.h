// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Containers/Array.h"
#include "Containers/ArrayView.h"
#include "Containers/Map.h"
#include "Containers/Set.h"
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

	/** When not none: the exports whose outer is an export that has a property of this name. Every export otherwise. */
	FName OuterProperty;

	static FNativeLayoutDeclaration EveryExport(const UScriptStruct* Layout) { return { Layout }; }
	static FNativeLayoutDeclaration ExportsInside(const UScriptStruct* Layout, FName OuterProperty) { return { Layout, OuterProperty }; }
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
	UE_API ~FNativeLayoutReader();

	/** The reader of the linker, or null. */
	UE_API static FNativeLayoutReader* Find(const FLinkerLoad* Linker);

	/**
	 * Finds the object of every import, resolving those nothing loaded refers to. To be
	 * called once the exports are loaded and before EndLoad, which dissociates the imports.
	 */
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

	/** The object a package index names, or null. */
	UObject* FindObject(FPackageIndex Index) const;

	/** The exports that have a property named Property. */
	const TSet<const UObject*>& FindExportsWith(FName Property);

	void LoadExportBytes();

	FLinkerLoad& Linker;
	TConstArrayView<FNativeLayoutDeclaration> Layouts;
	// The object of each import, once BindImports has run.
	TArray<UObject*> Imports;
	// What FindExportsWith found, by the name of the property.
	TMap<FName, TSet<const UObject*>> ExportsWithProperty;
	// The bytes of every export, from ExportBytesOffset in the file.
	TArray64<uint8> ExportBytes;
	int64 ExportBytesOffset = INDEX_NONE;
};

} // UE

#undef UE_API

#endif // UE_INTERNAL_UNIVERSAL_PLACEHOLDERS
