// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Containers/UnrealString.h"
#include "HAL/Platform.h"
#include "UObject/WeakObjectPtr.h"

class UObject;

namespace UE::AssetProvenanceEditorWorkflows
{
/** A file an export task writes, and the asset it is exported from. */
struct FExportedAsset
{
	/** Tells running exports apart, even nested ones to the same file. The same when the export starts and when it ends. */
	uint64 ExportId = 0;

	TWeakObjectPtr<UObject> Object;

	FString Filename;

	/** Set when the exporter writes several files for the asset. False when no exporter was found for the file's extension. */
	bool bExportsSeveralFiles = false;

	/** Set by scripted exports, which must not show dialogs. */
	bool bAutomated = false;

	/** Set when another export task runs this one, e.g. a level exporter exporting its meshes. That task may reference the file. */
	bool bIsNested = false;
};
}
