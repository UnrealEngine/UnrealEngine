// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "CoreTypes.h"
#include "UObject/PropertyPathName.h"

#define UE_API COREUOBJECT_API

class FArchive;
class UObject;

namespace UE
{

/**
* An object that configures the FUObjectSerializeContext for serialization of the object with the archive.
*
* Construct this on the stack within the scope that the object will be serialized.
* Objects that support creation of an InstanceDataObject (IDO) on load will create the IDO when this is destructed.
*/
struct FScopedObjectSerializeContext
{
	UE_API FScopedObjectSerializeContext(UObject* Object, FArchive& Archive);
	UE_API ~FScopedObjectSerializeContext();

	// specialized context specifically for serializing individual properties during IDTs
	FScopedObjectSerializeContext(UObject* Object, FArchive& Archive, const FPropertyPathName& PathBeingSerialized);

	FScopedObjectSerializeContext(const FScopedObjectSerializeContext&) = delete;
	FScopedObjectSerializeContext& operator=(const FScopedObjectSerializeContext&) = delete;

private:
#if WITH_EDITORONLY_DATA
	FArchive& Archive;
	UObject* const Object;
#endif
	UObject* SavedSerializedObject;
#if WITH_EDITORONLY_DATA
	int64 SavedSerializedObjectScriptStartOffset;
	int64 SavedSerializedObjectScriptEndOffset;
	bool bSavedTrackSerializedPropertyPath;
	bool bSavedTrackInitializedProperties;
	bool bSavedTrackSerializedProperties;
	bool bSavedTrackUnknownProperties;
	bool bSavedTrackUnknownEnumNames;
	bool bSavedImpersonateProperties;
	bool bCreateInstanceDataObject;
	FPropertyPathName SavedSerializedPropertyPath;
#endif
};

} // UE

namespace UE::CoreUObject
{

/**
 * Tells SkipToEndOfExport where the export ends that a loader reads on this thread.
 * Reading an export can load another one, so scopes nest and have to end in the reverse order.
 */
class FExportReadScope
{
public:
	/** @param InEndOffset The position in the archive right after the export's data. */
	FExportReadScope(const FArchive& InArchive, const UObject* InObject, int64 InEndOffset);
	~FExportReadScope();

	FExportReadScope(const FExportReadScope&) = delete;
	FExportReadScope& operator=(const FExportReadScope&) = delete;

	const FArchive& Archive;
	const UObject* const Object;
	const int64 EndOffset;

private:
	const FExportReadScope* const Outer;
};

/**
 * Moves the archive past the data that is left in the export of an object. Call it from the object's Serialize, as its last
 * read, when the rest of the data can't be read.
 *
 * Only does something while a loader reads the object's own export with this archive. Duplication, undo and other archives in
 * memory can hold more than this object, so their position doesn't change. It also doesn't change after a read past the end of the
 * export, which the loader reports as an error.
 */
UE_API void SkipToEndOfExport(FArchive& Ar, const UObject* Object);

} // UE::CoreUObject

#undef UE_API
