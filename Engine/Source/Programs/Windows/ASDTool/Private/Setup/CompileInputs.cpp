// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "CompileInputs.h"

#include "Utils/ASDHashUtils.h"
#include "Utils/ASDToolUtil.h"

#include "Hash/Blake3.h"

namespace ASDTool
{

/** Bump when fields or their encoding change. */
static constexpr uint32 CompileInputsSchemeVersion = 2;

/** Stable token per backend; enum values are not part of the identity. */
static const TCHAR* GetPSDBBackendToken(EPSDBBackend Backend)
{
	switch (Backend)
	{
		case EPSDBBackend::Sql:
			return TEXT("Sql");
		case EPSDBBackend::D3D12:
			return TEXT("D3D12");
		default:
			checkNoEntry();
			return TEXT("Unknown");
	}
}

FToolCompileIdentity MakeToolCompileIdentity(const FIoHash& CompilerDllHash)
{
	FToolCompileIdentity Identity;
	Identity.SchemeVersion = CompileInputsSchemeVersion;
	Identity.FormatVersion = ASDCompileFormatVersion;
	Identity.CompilerDllHash = CompilerDllHash;
	return Identity;
}

bool GetToolCompileIdentity(FToolCompileIdentity& OutIdentity, FString& OutError)
{
	const FString CompilerDll = FindAgilitySDKFile(TEXT("D3D12StateObjectCompiler.dll"));
	FIoHash CompilerDllHash;
	int64 CompilerDllSize = 0;
	if (CompilerDll.IsEmpty() || !ASDCore::HashFileContents(CompilerDll, CompilerDllHash, CompilerDllSize))
	{
		OutError = FString::Printf(TEXT("Could not find or hash D3D12StateObjectCompiler.dll ('%s')."), *CompilerDll);
		return false;
	}
	OutIdentity = MakeToolCompileIdentity(CompilerDllHash);
	return true;
}

FIoHash ComputeToolCompileId(const FToolCompileIdentity& Identity)
{
	FBlake3 Hasher;
	UpdateLenString(Hasher, TEXT("ASD_TOOL_COMPILE_IDENTITY"));
	UpdatePOD(Hasher, Identity.SchemeVersion);
	UpdatePOD(Hasher, Identity.FormatVersion);
	UpdatePOD(Hasher, Identity.CompilerDllHash);
	return FIoHash(Hasher.Finalize());
}

FIoHash ComputeCompileInputsId(const FCompileInputsDesc& Desc)
{
	FBlake3 Hasher;

	UpdateLenString(Hasher, TEXT("ASD_COMPILE_INPUTS"));
	UpdatePOD(Hasher, ComputeToolCompileId(MakeToolCompileIdentity(Desc.CompilerDllHash)));

	UpdateLenString(Hasher, Desc.IHV);
	UpdateLenString(Hasher, Desc.AdapterFamily);
	UpdatePOD(Hasher, Desc.ABI);
	UpdateLenString(Hasher, Desc.CompilerVersion);
	UpdatePOD(Hasher, Desc.PluginDllHash);
	UpdatePOD(Hasher, Desc.AppProfileVersion);

	UpdateLenString(Hasher, Desc.Identity.AppName);
	UpdateLenString(Hasher, Desc.Identity.ExeFilename);
	UpdateLenString(Hasher, Desc.Identity.EngineName);
	UpdatePOD(Hasher, Desc.Identity.AppVersion);
	UpdatePOD(Hasher, Desc.Identity.EngineVersion);

	UpdateLenString(Hasher, GetPSDBBackendToken(Desc.PSDBBackend));

	TArray<const FCompileInputsOutput*> SortedOutputs;
	SortedOutputs.Reserve(Desc.Outputs.Num());
	for (const FCompileInputsOutput& Output : Desc.Outputs)
	{
		SortedOutputs.Add(&Output);
	}
	SortedOutputs.Sort([](const FCompileInputsOutput& A, const FCompileInputsOutput& B)
	{
		return A.Name.Compare(B.Name, ESearchCase::CaseSensitive) < 0;
	});

	UpdatePOD(Hasher, (uint64)SortedOutputs.Num());
	for (const FCompileInputsOutput* Output : SortedOutputs)
	{
		UpdateLenString(Hasher, Output->Name);
		UpdateLenString(Hasher, Output->SODBName);
		UpdatePOD(Hasher, Output->SODBId);
		// Only when set, so the CompileInputsId of every other library stays what it was
		if (!Output->OnDemandInputsId.IsZero())
		{
			UpdateLenString(Hasher, TEXT("OnDemand"));
			UpdatePOD(Hasher, Output->OnDemandInputsId);
		}
	}

	return FIoHash(Hasher.Finalize());
}

FIoHash ComputePublishFolderId(const FIoHash& CompileInputsId, const FIoHash& ArtifactId)
{
	FBlake3 Hasher;
	UpdateLenBytes(Hasher, CompileInputsId.GetBytes(), sizeof(FIoHash::ByteArray));
	UpdateLenBytes(Hasher, ArtifactId.GetBytes(), sizeof(FIoHash::ByteArray));
	return FIoHash(Hasher.Finalize());
}

FString MakePublishedPSDBPath(const FIoHash& CompileInputsId, const FIoHash& ArtifactId, const FString& Name)
{
	return FString::Printf(TEXT("%s/%s/%s"), PublishedDataDirectoryName,
		*LexToString(ComputePublishFolderId(CompileInputsId, ArtifactId)), *Name);
}

} // namespace ASDTool
