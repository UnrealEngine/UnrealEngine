// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "CoreMinimal.h"
#include "Memory/SharedBuffer.h"

class FJsonObject;
struct FIoHash;
namespace UE
{
	class FS3Client;
	class FS3ClientCredentials;
}

namespace ASDTool
{
/** Read a hash string; callers decide whether a zero hash is valid. */
bool TryReadJsonHash(const TSharedPtr<FJsonObject>& Object, const TCHAR* FieldName, FIoHash& OutHash);

/** Read an unsigned decimal string, rejecting signs, whitespace and overflow. */
bool TryReadJsonUInt64(const TSharedPtr<FJsonObject>& Object, const TCHAR* FieldName, uint64& OutValue);

inline constexpr TCHAR CompileTempDirectoryName[] = TEXT("Temp");
// Published artifacts live in <publish root>/PSDBData/; cleanup never removes it.
inline constexpr TCHAR PublishedDataDirectoryName[] = TEXT("PSDBData");

FString SanitizeCompileTempComponent(const FString& Component);
FString MakeCompileJobTempDirectory(const FString& TempRoot, const FString& AdapterFamily, uint64 ABI, int32 JobIndex, const TCHAR* BackendName);
/** Key of a (family, ABI) publish group. Uses the raw family name, unlike the sanitized temp paths. */
FString MakePSDBGroupKey(const FString& AdapterFamily, uint64 ABI);

/** Encode an S3 object key as a URL path, preserving '/' separators. */
FString EncodeS3ObjectKeyForUrl(const FString& Key);

/** Load a profile from an AWS shared-credentials file. Logs an error prefixed with CommandLabel on failure. */
bool LoadS3Credentials(const FString& CredentialsFile, const FString& CredentialsProfile, const TCHAR* CommandLabel,
	UE::FS3ClientCredentials& OutCredentials);

struct FS3ObjectData
{
	FSharedBuffer Body;

	/** Opaque ETag including quotes; empty if the response had none. */
	FString ETag;
};

/** GET one object. Returns false on any failure, including a missing object. OutError describes
 *  the failure; logging is left to the caller since some reads only reconcile a failed upload. */
bool ReadS3Object(UE::FS3Client& Client, const FString& Bucket, const FString& Key,
	FS3ObjectData& OutObject, FString& OutError);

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
