// Copyright Epic Games, Inc. All Rights Reserved.

#include "RenderCooker/ShaderCookHost.h"

#include "Cooker/CookHost.h"
#include "CookOnTheSide/CookLog.h"
#include "DataDrivenShaderPlatformInfo.h"
#include "GlobalShader.h"
#include "GlobalShaderMapCompiling.h"
#include "Interfaces/ITargetPlatform.h"
#include "Interfaces/ITargetPlatformManagerModule.h"
#include "Misc/Guid.h"
#include "RHIStrings.h"
#include "ShaderCompileJobManager.h"
#include "ShaderSymbolExport.h"

namespace UE::Cook
{

class FDefaultShaderCookHost final : public IShaderCookHost
{
public:
	virtual void SkipShaderCompilation(bool bSkip) override {}
	virtual void SetAllowForIncompleteShaderMaps(bool bAllow) override {}
	virtual const FGuid& GetMaterialShaderMapDDCGuid() const override;
	virtual void WriteShaderStats() override {}
	virtual void RecompileGlobalShaders(const FString& PlatformName, bool bChangedOnly, const FString& OutputDirectory) override;
	virtual TUniquePtr<IShaderRecompileRequest> ReadShaderRecompileRequest(const FString& PlatformName, FArchive& Ar) override;
	virtual bool RecompileChangedShaders(const FString& PlatformName) override;
	virtual int32 RunShaderPipelineCacheTools(const FString& Args) override;
	virtual IMPCollector* CreateShaderStatsCollector(bool bDirector) override;
	virtual void ShutdownShaderCompilers(TConstArrayView<const ITargetPlatform*> TargetPlatforms, TConstArrayView<FString> MetadataDirectories) override;
};

const FGuid& FDefaultShaderCookHost::GetMaterialShaderMapDDCGuid() const
{
	static const FGuid Guid;
	return Guid;
}

// The process never had the global shaders of an earlier version of the sources, so the changed ones and all of them
// are the same: what the cache has not got is compiled.
void FDefaultShaderCookHost::RecompileGlobalShaders(const FString& PlatformName, bool bChangedOnly, const FString& OutputDirectory)
{
	ITargetPlatform* TargetPlatform = GetTargetPlatformManagerRef().FindTargetPlatform(PlatformName);
	TArray<FName> ShaderFormats;
	TargetPlatform->GetAllTargetedShaderFormats(ShaderFormats);
	for (FName ShaderFormat : ShaderFormats)
	{
		const EShaderPlatform Platform = ShaderFormatToLegacyShaderPlatform(ShaderFormat);
		CompileGlobalShaderMap(Platform, TargetPlatform, false);
		GShaderCompileJobManager->FinishCompilation(TEXT("Global"), { GlobalShaderMapId });
		SaveGlobalShaderFile(Platform, OutputDirectory, TargetPlatform);
	}
}

TUniquePtr<IShaderRecompileRequest> FDefaultShaderCookHost::ReadShaderRecompileRequest(const FString& PlatformName, FArchive& Ar)
{
	return nullptr;
}

bool FDefaultShaderCookHost::RecompileChangedShaders(const FString& PlatformName)
{
	return false;
}

int32 FDefaultShaderCookHost::RunShaderPipelineCacheTools(const FString& Args)
{
	UE_LOGF(LogCook, Error, "This process has no shader pipeline cache tools.");
	return 1;
}

IMPCollector* FDefaultShaderCookHost::CreateShaderStatsCollector(bool bDirector)
{
	return nullptr;
}

void FDefaultShaderCookHost::ShutdownShaderCompilers(TConstArrayView<const ITargetPlatform*> TargetPlatforms, TConstArrayView<FString> MetadataDirectories)
{
	for (int32 Index = 0; Index < TargetPlatforms.Num(); ++Index)
	{
		TArray<FName> ShaderFormats;
		TargetPlatforms[Index]->GetAllTargetedShaderFormats(ShaderFormats);
		for (FName ShaderFormat : ShaderFormats)
		{
			FShaderSymbolExport::Shutdown(ShaderFormat, MetadataDirectories.IsValidIndex(Index) ? MetadataDirectories[Index] : FString());
		}
	}
}

static FDefaultShaderCookHost GDefaultShaderCookHost;
static IShaderCookHost* GShaderCookHost = &GDefaultShaderCookHost;

void SetShaderCookHost(IShaderCookHost& Host)
{
	GShaderCookHost = &Host;
}

IShaderCookHost& GetShaderCookHost()
{
	return *GShaderCookHost;
}

} // namespace UE::Cook
