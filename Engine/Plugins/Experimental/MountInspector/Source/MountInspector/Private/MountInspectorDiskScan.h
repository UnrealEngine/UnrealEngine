// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "IO/IoDispatcherDebugInfo.h"

#if UE_WITH_IODISPATCHER_DEBUG_INFO

#include "Containers/Array.h"
#include "Containers/ArrayView.h"
#include "Containers/UnrealString.h"

class FMountInspectorDiskScan
{
public:
	/**
	 * Recursively lists the .pak, .utoc, .uondemandtoc, .ucas and .sig files under Folders. Appends full, normalized paths to OutFiles.
	 * Iterates the platform file directly below FPakPlatformFile, the layer its startup pak search uses, so sandbox or network
	 * layers are respected. Falls back to the physical platform file when there is no pak layer. FPakPlatformFile itself is not
	 * used because it also lists the files inside mounted paks.
	 * Can be slow on some platforms, so it never runs per frame.
	 */
	static void Scan(TConstArrayView<FString> Folders, TArray<FString>& OutFiles);

	/** Checks one file on the same platform file layer as Scan, so a file outside the scanned folders can still be found. */
	static bool FileExists(const FString& FullPath);
};

#endif // UE_WITH_IODISPATCHER_DEBUG_INFO
