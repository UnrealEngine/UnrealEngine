// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Commandlets/ShaderPipelineCacheToolsCommandlet.h"
#include "Cooker/IShaderRecompileRequest.h"
#include "Cooker/ODSCClientData.h"
#include "MaterialShared.h"
#include "Materials/MaterialInterface.h"
#include "RenderCooker/IShaderCookHost.h"
#include "ShaderCompiler.h"
#include "ShaderStats.h"
#include "ShaderStatsCollector.h"
#include "UObject/StrongObjectPtr.h"

namespace UE::Cook
{

class FEditorShaderRecompileRequest final : public IShaderRecompileRequest
{
public:
	FEditorShaderRecompileRequest(const FString& PlatformName, FArchive& Ar)
		: Data(PlatformName, &ModifiedFiles, &MeshMaterialMaps, &GlobalShaderMap)
	{
		Ar << Data;
		Data.LoadedMaterialsToRecompile = &LoadedMaterials;
		Data.ODSCCustomLoadMaterial = &FODSCClientData::FindMaterial;
	}

	virtual void Recompile(const FString& OutputDirectory) override
	{
		if (Data.CommandType != ODSCRecompileCommand::ResetMaterialCache)
		{
			FODSCClientData::ReloadChangedPackages();
			RecompileShadersForRemote(Data, OutputDirectory);
		}
		// Released here, on the game thread, so that the materials can be collected before the waiting connection thread wakes up.
		LoadedMaterials.Empty();
	}

	virtual void WriteResult(FArchive& Ar) override
	{
		Ar << MeshMaterialMaps;
		Ar << GlobalShaderMap;
	}

private:
	TArray<FString> ModifiedFiles;
	TArray<uint8> MeshMaterialMaps;
	TArray<uint8> GlobalShaderMap;
	TArray<TStrongObjectPtr<UMaterialInterface>> LoadedMaterials;
	FShaderRecompileData Data;
};

class FEditorShaderCookHost final : public IShaderCookHost
{
public:
	FEditorShaderCookHost();

	virtual void SkipShaderCompilation(bool bSkip) override;
	virtual void SetAllowForIncompleteShaderMaps(bool bAllow) override;
	virtual void WriteShaderStats() override;
	virtual void RecompileGlobalShaders(const FString& PlatformName, bool bChangedOnly, const FString& OutputDirectory) override;
	virtual TUniquePtr<IShaderRecompileRequest> ReadShaderRecompileRequest(const FString& PlatformName, FArchive& Ar) override;
	virtual bool RecompileChangedShaders(const FString& PlatformName) override;
	virtual int32 RunShaderPipelineCacheTools(const FString& Args) override;
	virtual IMPCollector* CreateShaderStatsCollector(bool bCoordinator) override;
	virtual void ShutdownShaderCompilers(TConstArrayView<const ITargetPlatform*> TargetPlatforms, TConstArrayView<FString> MetadataDirectories) override;
};

// The editor cooks rendering resources: it is the shader host of RenderCooker, whose steps plug into every cook.
static FEditorShaderCookHost GEditorShaderCookHost;

FEditorShaderCookHost::FEditorShaderCookHost()
{
	SetShaderCookHost(*this);
}

void FEditorShaderCookHost::SkipShaderCompilation(bool bSkip)
{
	GShaderCompilingManager->SkipShaderCompilation(bSkip);
}

void FEditorShaderCookHost::SetAllowForIncompleteShaderMaps(bool bAllow)
{
	GShaderCompilingManager->SetAllowForIncompleteShaderMaps(bAllow);
}

void FEditorShaderCookHost::RecompileGlobalShaders(const FString& PlatformName, bool bChangedOnly, const FString& OutputDirectory)
{
	TArray<uint8> GlobalShaderMap;
	FShaderRecompileData Data(PlatformName, SP_NumPlatforms, bChangedOnly ? ODSCRecompileCommand::Changed : ODSCRecompileCommand::Global, nullptr, nullptr, &GlobalShaderMap);
	Data.ODSCCustomLoadMaterial = &FODSCClientData::FindMaterial;
	RecompileShadersForRemote(Data, OutputDirectory);
}

TUniquePtr<IShaderRecompileRequest> FEditorShaderCookHost::ReadShaderRecompileRequest(const FString& PlatformName, FArchive& Ar)
{
	return MakeUnique<FEditorShaderRecompileRequest>(PlatformName, Ar);
}

bool FEditorShaderCookHost::RecompileChangedShaders(const FString& PlatformName)
{
	return RecompileChangedShadersForPlatform(PlatformName);
}

int32 FEditorShaderCookHost::RunShaderPipelineCacheTools(const FString& Args)
{
	return UShaderPipelineCacheToolsCommandlet::StaticMain(Args);
}

IMPCollector* FEditorShaderCookHost::CreateShaderStatsCollector(bool bCoordinator)
{
	return new FShaderStatsAggregator(bCoordinator ? FShaderStatsAggregator::EMode::Coordinator : FShaderStatsAggregator::EMode::Worker);
}

void FEditorShaderCookHost::ShutdownShaderCompilers(TConstArrayView<const ITargetPlatform*> TargetPlatforms, TConstArrayView<FString> MetadataDirectories)
{
	::ShutdownShaderCompilers(TargetPlatforms, MetadataDirectories);
}

void FEditorShaderCookHost::WriteShaderStats()
{
	FShaderStatsFunctions::WriteShaderStats();
}

} // namespace UE::Cook
