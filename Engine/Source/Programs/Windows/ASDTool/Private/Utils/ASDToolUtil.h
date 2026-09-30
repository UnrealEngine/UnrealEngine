// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"

class FJsonObject;
struct FIoHash;

namespace ASDTool
{
/** Read a hash string; callers decide whether a zero hash is valid. */
bool TryReadJsonHash(const TSharedPtr<FJsonObject>& Object, const TCHAR* FieldName, FIoHash& OutHash);

/** Read an unsigned decimal string, rejecting signs, whitespace and overflow. */
bool TryReadJsonUInt64(const TSharedPtr<FJsonObject>& Object, const TCHAR* FieldName, uint64& OutValue);

inline constexpr TCHAR CompileTempDirectoryName[] = TEXT("Temp");

FString SanitizeCompileTempComponent(const FString& Component);
FString MakeCompileJobTempDirectory(const FString& TempRoot, const FString& AdapterFamily, uint64 ABI, int32 JobIndex, const TCHAR* BackendName);

//--------------------------------------------------------------------------------------------------
// Process execution
//--------------------------------------------------------------------------------------------------

/** Run a process and capture stdout. Returns exit code.
 *  If bLogOutput is true, logs lines in real-time with progress-line (\r) handling. */
int32 RunProcess(const FString& ExePath, const FString& Args, FString& OutOutput, bool bLogOutput = false);

//--------------------------------------------------------------------------------------------------
// AgilitySDK path helpers
//
// AGILITY_SDK_VERSION_STRING is injected by ASDTool.Build.cs from AgilitySDK.DefaultVersion,
// keeping it in sync with the rest of the engine without hardcoding the version here.
//--------------------------------------------------------------------------------------------------

/** Returns the absolute path to a named file in the AgilitySDK x64 binaries directory, or empty
 *  string if not found. Used for D3D12StateObjectCompiler.exe / .dll and for D3D12Core.dll when
 *  loaded directly (e.g. FSODBFactory::Initialize) bypassing the D3D12SDKPath export. */
FString FindAgilitySDKFile(const FString& Filename);

} // namespace ASDTool
