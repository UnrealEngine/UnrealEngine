// Copyright Epic Games, Inc. All Rights Reserved.

#include "CompileInputs.h"

#include "Utils/ASDHashUtils.h"
#include "Utils/ASDToolUtil.h"

#include "Hash/Blake3.h"

namespace ASDTool
{

/** Bump when fields or their encoding change. */
static constexpr uint32 CompileInputsSchemeVersion = 1;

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

FIoHash ComputeCompileInputsId(const FCompileInputsDesc& Desc)
{
	FBlake3 Hasher;

	UpdateLenString(Hasher, TEXT("ASD_COMPILE_INPUTS"));
	UpdatePOD(Hasher, CompileInputsSchemeVersion);
	UpdatePOD(Hasher, ASDCompileFormatVersion);

	UpdateLenString(Hasher, Desc.IHV);
	UpdateLenString(Hasher, Desc.AdapterFamily);
	UpdatePOD(Hasher, Desc.ABI);
	UpdateLenString(Hasher, Desc.CompilerVersion);
	UpdatePOD(Hasher, Desc.PluginDllHash);
	UpdatePOD(Hasher, Desc.CompilerDllHash);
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
