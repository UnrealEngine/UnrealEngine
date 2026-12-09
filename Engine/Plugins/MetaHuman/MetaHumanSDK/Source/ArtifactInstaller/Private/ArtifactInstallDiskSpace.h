// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Containers/Array.h"
#include "Containers/ArrayView.h"
#include "Containers/UnrealString.h"
#include "CoreTypes.h"
#include "Misc/Optional.h"
#include "Templates/Function.h"

namespace UE::ArtifactInstaller::Private
{
struct FArtifactInstallDiskSpaceVolume
{
	FString Id;
	uint64 FreeBytes = 0;
};

bool ProbeInstallDiskSpace(const FString& TargetFilename, FArtifactInstallDiskSpaceVolume& OutVolume);

struct FArtifactInstallDiskSpaceFile
{
	FString Filename;
	uint64 RequiredBytes = 0;
};

struct FArtifactInstallDiskSpaceResult
{
	FString Filename;
	uint64 RequiredBytes = 0;
	uint64 FreeBytes = 0;
	bool bProbeFailed = false;
};

struct FArtifactInstallDiskSpaceSnapshot
{
	int32 FirstFileIndex = INDEX_NONE;
	uint64 AvailableBytes = 0;
};

TOptional<FArtifactInstallDiskSpaceResult> FindInstallDiskSpaceFailure(
	TConstArrayView<FArtifactInstallDiskSpaceFile> Files,
	TFunctionRef<bool(const FString&, FArtifactInstallDiskSpaceVolume&)> Probe,
	TArray<FArtifactInstallDiskSpaceSnapshot>& OutDestinations,
	bool bForceFailure = false);
}
