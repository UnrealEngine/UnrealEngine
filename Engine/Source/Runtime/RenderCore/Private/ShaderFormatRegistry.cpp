// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "ShaderFormatRegistry.h"

#include "Containers/Map.h"
#include "Interfaces/IShaderFormat.h"
#include "Interfaces/IShaderFormatModule.h"
#include "Logging/StructuredLog.h"
#include "Misc/ScopeRWLock.h"
#include "Modules/ModuleManager.h"
#include "ShaderCompilerCore.h"
#include "ShaderCore.h"

namespace UE::ShaderFormats
{

struct FRegistry
{
	FRWLock Lock;
	FHintSource HintSource;
	TArray<const IShaderFormat*> Formats;
	TMap<FName, uint32> Versions;
	bool bLoaded = false;
};

static FRegistry& GetRegistry()
{
	static FRegistry Registry;
	return Registry;
}

static const IShaderFormat* LoadFormat(FRegistry& Registry, FName ModuleName)
{
	IShaderFormatModule* Module = FModuleManager::LoadModulePtr<IShaderFormatModule>(ModuleName);
	const IShaderFormat* Format = Module ? Module->GetShaderFormat() : nullptr;
	if (Format && !Registry.Formats.Contains(Format))
	{
		Registry.Formats.Add(Format);
		TArray<FName> Names;
		Format->GetSupportedFormats(Names);
		for (FName Name : Names)
		{
			Registry.Versions.FindOrAdd(Name, Format->GetVersion(Name));
		}
	}
	return Format;
}

static void Load(FRegistry& Registry)
{
	Registry.Formats.Reset();
	Registry.Versions.Reset();

	if (Registry.HintSource)
	{
		TArray<FName> ModuleHints;
		TArray<FName> RequiredFormats;
		Registry.HintSource(ModuleHints, RequiredFormats);
		for (FName ModuleName : ModuleHints)
		{
			LoadFormat(Registry, ModuleName);
		}

		const FName* Missing = RequiredFormats.FindByPredicate([&Registry](FName Format) { return !Registry.Versions.Contains(Format); });
		if (!Missing)
		{
			return;
		}
		UE_LOGF(LogShaders, Log, "Unable to find shader format %ls from hinted modules, loading all potential format modules to find it", *Missing->ToString());
	}

	TArray<FName> ModuleNames;
	FModuleManager::Get().FindModules(SHADERFORMAT_MODULE_WILDCARD, ModuleNames);
	if (ModuleNames.IsEmpty())
	{
#if IS_PROGRAM
		// A program can ask for shader formats without being built against any, so this is not an error there.
		UE_LOGF(LogShaders, Log, "No target shader formats found!");
#else
		UE_LOGF(LogShaders, Error, "No target shader formats found!");
#endif
	}

	for (FName ModuleName : ModuleNames)
	{
		if (const IShaderFormat* Format = LoadFormat(Registry, ModuleName))
		{
			UE_LOGF(LogShaders, Log, "Loaded format module %ls", *ModuleName.ToString());
			TArray<FName> Names;
			Format->GetSupportedFormats(Names);
			for (FName Name : Names)
			{
				UE_LOGF(LogShaders, Log, "  %ls", *Name.ToString());
			}
		}
	}
}

static const FRegistry& GetLoadedRegistry()
{
	FRegistry& Registry = GetRegistry();
	{
		FReadScopeLock ReadLock(Registry.Lock);
		if (Registry.bLoaded)
		{
			return Registry;
		}
	}

	FWriteScopeLock WriteLock(Registry.Lock);
	if (!Registry.bLoaded)
	{
		Load(Registry);
		Registry.bLoaded = true;
	}
	return Registry;
}

void SetHintSource(FHintSource Source)
{
	FRegistry& Registry = GetRegistry();
	FWriteScopeLock WriteLock(Registry.Lock);
	Registry.HintSource = MoveTemp(Source);
	Registry.bLoaded = false;
}

const TArray<const IShaderFormat*>& GetAll()
{
	return GetLoadedRegistry().Formats;
}

const IShaderFormat* Find(FName Format)
{
	return FindShaderFormat(Format, GetAll());
}

uint32 GetVersion(FName Format)
{
	const uint32* Version = GetLoadedRegistry().Versions.Find(Format);
	if (!Version)
	{
		UE_LOGF(LogShaders, Fatal, "ShaderFormat not found for %ls!", *Format.ToString());
		return INDEX_NONE;
	}
	return *Version;
}

} // namespace UE::ShaderFormats
