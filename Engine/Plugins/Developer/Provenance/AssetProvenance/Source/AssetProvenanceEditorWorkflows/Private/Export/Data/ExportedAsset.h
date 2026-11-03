// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Containers/UnrealString.h"
#include "UObject/WeakObjectPtr.h"

class UExporter;
class UObject;

namespace UE::AssetProvenanceEditorWorkflows
{
/** A file an export just wrote, and the asset it was exported from. */
struct FExportedAsset
{
	TWeakObjectPtr<UObject> Object;

	TWeakObjectPtr<UExporter> Exporter;

	FString Filename;

	/** Set by scripted exports, which must not show dialogs. */
	bool bAutomated = false;
};
}
