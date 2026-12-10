// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

/*=============================================================================
	ShaderCompilerEditor.cpp:
	Platform independent shader compilations functions intended for WITH_EDITOR only.
=============================================================================*/

#if WITH_EDITOR

#include "ShaderCompilerPrivate.h"

#include "CoreMinimal.h"
#include "Containers/Utf8String.h"
#include "GlobalShader.h"
#include "ShaderSymbolExport.h"
#include "ShaderSymbolsCacheManager.h"
#include "ShaderCacheSandbox.h"
#include "Interfaces/ITargetPlatform.h"
#include "Interfaces/ITargetPlatformManagerModule.h"
#include "Logging/StructuredLog.h"
#include "MaterialShared.h"
#include "Materials/MaterialSharedPrivate.h"
#include "Materials/Material.h"
#include "Materials/MaterialBuildData.h"
#include "Materials/MaterialInstance.h"
#include "ProfilingDebugging/CookStats.h"
#include "ProfilingDebugging/DiagnosticTable.h"
#include "ProfilingDebugging/LoadTimeTracker.h"
#include "ProfilingDebugging/StallDetector.h"
#include "Serialization/NameAsStringProxyArchive.h"
#include "ShaderDiagnostics.h"
#include "ShaderSerialization.h"
#include "UObject/Linker.h"
#include "UObject/Package.h"
#include "UObject/UObjectIterator.h"
#include "UnrealEngine.h"

#include "Serialization/ArchiveSavePackageDataBuffer.h"
#include "UObject/UObjectGlobals.h"
#include "DerivedDataCache.h"
#include "DerivedDataRequestOwner.h"
#include "TextureCompiler.h"
#include "Rendering/StaticLightingSystemInterface.h"
#include "DirectoryWatcherModule.h"
#include "IDirectoryWatcher.h"

#if WITH_ODSC
#include "ODSC/ODSCManager.h"
#include "UnrealEngine.h"
#endif


#if 0 // UNUSED
static FDelayedAutoRegisterHelper GKickOffShaderAutoGenForPlatforms(EDelayedRegisterRunPhase::DeviceProfileManagerReady, []
{
	// also do this for all active target platforms (e.g. when cooking)
	ITargetPlatformManagerModule* TPM = GetTargetPlatformManager();
	if (TPM)
	{
		const TArray<ITargetPlatform*>& Platforms = TPM->GetActiveTargetPlatforms();

		for (int32 Index = 0; Index < Platforms.Num(); ++Index)
		{
			TArray<FName> DesiredShaderFormats;
			checkf(Platforms[Index], TEXT("Null platform on the list of active platforms!"));
			Platforms[Index]->GetAllTargetedShaderFormats(DesiredShaderFormats);

			for (int32 FormatIndex = 0; FormatIndex < DesiredShaderFormats.Num(); ++FormatIndex)
			{
				FShaderCompileUtilities::GenerateBrdfHeaders(DesiredShaderFormats[FormatIndex]);
			}
		}
	}

	// also do this for the editor mobile preview
	EShaderPlatform MobilePreviewShaderPlatform = GShaderPlatformForFeatureLevel[ERHIFeatureLevel::ES3_1];
	if (MobilePreviewShaderPlatform != SP_NumPlatforms)
	{
		FShaderCompileUtilities::GenerateBrdfHeaders(MobilePreviewShaderPlatform);
	}
});
#endif


static void SaveShaderMapsForRemote(ITargetPlatform* TargetPlatform, const TMap<FString, TArray<TRefCountPtr<FMaterialShaderMap>>>& CompiledShaderMaps, TArray<uint8>* OutArray)
{
	// write the shader compilation info to memory, converting fnames to strings
	TOptional<FArchiveSavePackageDataBuffer> ArchiveSavePackageData;
	FMemoryWriter MemWriter(*OutArray, true);
	FNameAsStringProxyArchive Ar(MemWriter);

	if (TargetPlatform != nullptr)
	{
		ArchiveSavePackageData.Emplace(TargetPlatform);
		Ar.SetSavePackageData(&ArchiveSavePackageData.GetValue());
	}

	// save out the shader map to the byte array
	FMaterialShaderMap::SaveForRemoteRecompile(Ar, CompiledShaderMaps);
}

FShaderRecompileData::FShaderRecompileData(const FString& InPlatformName, TArray<FString>* OutModifiedFiles, TArray<uint8>* OutMeshMaterialMaps, TArray<uint8>* OutGlobalShaderMap)
	: PlatformName(InPlatformName),
	ModifiedFiles(OutModifiedFiles),
	MeshMaterialMaps(OutMeshMaterialMaps),
	GlobalShaderMap(OutGlobalShaderMap)
{
}

FShaderRecompileData::FShaderRecompileData(const FString& InPlatformName, EShaderPlatform InShaderPlatform, ODSCRecompileCommand InCommandType, TArray<FString>* OutModifiedFiles, TArray<uint8>* OutMeshMaterialMaps, TArray<uint8>* OutGlobalShaderMap)
	: PlatformName(InPlatformName),
	ShaderPlatform(InShaderPlatform),
	ModifiedFiles(OutModifiedFiles),
	MeshMaterialMaps(OutMeshMaterialMaps),
	CommandType(InCommandType),
	GlobalShaderMap(OutGlobalShaderMap)
{
}

FArchive& operator<<(FArchive& Ar, FShaderRecompileData& RecompileData)
{

	int32 iShaderPlatform = static_cast<int32>(RecompileData.ShaderPlatform);
	int32 iFeatureLevel = static_cast<int32>(RecompileData.FeatureLevel);
	int32 iQualityLevel = static_cast<int32>(RecompileData.QualityLevel);

	Ar << RecompileData.MaterialsToLoad;
	Ar << RecompileData.ShaderTypesToLoad;
	Ar << RecompileData.ExtraCompilerFlags;
	Ar << iShaderPlatform;
	Ar << iFeatureLevel;
	Ar << iQualityLevel;
	Ar << RecompileData.CommandType;
	Ar << RecompileData.ShadersToRecompile;

	if (Ar.IsLoading())
	{
		RecompileData.ShaderPlatform = static_cast<EShaderPlatform>(iShaderPlatform);
		RecompileData.FeatureLevel = static_cast<ERHIFeatureLevel::Type>(iFeatureLevel);
		RecompileData.QualityLevel = static_cast<EMaterialQualityLevel::Type>(iQualityLevel);
	}

	return Ar;
}

static void CompileODSCMaterialsForRemoteRecompile(TArray<FODSCRequestPayload> ShadersToRecompile, TMap<FString, TArray<TRefCountPtr<class FMaterialShaderMap>>>& OutShaderMaps,
	TFunction<UMaterialInterface*(const FString&)> ODSCCustomLoadMaterial)
{
	TRACE_CPUPROFILER_EVENT_SCOPE(UMaterial::CompileODSCMaterialsForRemoteRecompile);

	// Build a map from UMaterial / UMaterialInstance to the resources which are being compiled
	TMap<FString, TArray<FMaterialResource*> > CompilingResources;

	if (ShadersToRecompile.Num())
	{
		UE_LOGF(LogShaders, Display, "Received %d shaders to compile.", ShadersToRecompile.Num());
	}

	// Group all shader types we need to compile by material so we can issue them all in a single call.
	struct FShadersToCompile
	{
		EShaderPlatform ShaderPlatform;
		ERHIFeatureLevel::Type FeatureLevel;
		EMaterialQualityLevel::Type QualityLevel;
		TArray<const FVertexFactoryType*> VFTypes;
		TArray<const FShaderPipelineType*> PipelineTypes;
		TArray<const FShaderType*> ShaderTypes;
		FString OriginalMaterialName;
	};
	TMap<UMaterialInterface*, FShadersToCompile> CoalescedShadersToCompile;
	
	TSet<FString> MaterialsFailingToLoad;
	for (const FODSCRequestPayload& payload : ShadersToRecompile)
	{
		UE_LOGF(LogShaders, Verbose, "");
		UE_LOGF(LogShaders, Verbose, "Material:    %ls ", *payload.MaterialName);

		UMaterialInterface* MaterialInterface = nullptr;
		if (ODSCCustomLoadMaterial)
		{
			MaterialInterface = ODSCCustomLoadMaterial(payload.MaterialName);
		}
		else
		{
			MaterialInterface = LoadObject<UMaterialInterface>(nullptr, *payload.MaterialName);
		}

		if (!MaterialInterface)
		{
			MaterialsFailingToLoad.Add(payload.MaterialName);
		}

		if (MaterialInterface)
		{
			FShadersToCompile& Shaders = CoalescedShadersToCompile.FindOrAdd(MaterialInterface);
			const FVertexFactoryType* VFType = FVertexFactoryType::GetVFByName(payload.VertexFactoryName);
			const FShaderPipelineType* PipelineType = FShaderPipelineType::GetShaderPipelineTypeByName(payload.PipelineName);

			Shaders.ShaderPlatform = payload.ShaderPlatform;
			Shaders.FeatureLevel = payload.FeatureLevel;
			Shaders.QualityLevel = payload.QualityLevel;
			Shaders.OriginalMaterialName = payload.MaterialName;

			if (VFType)
			{
				UE_LOGF(LogShaders, Verbose, "VF Type:     %ls ", *payload.VertexFactoryName);
			}

			if (PipelineType)
			{
				UE_LOGF(LogShaders, Verbose, "Pipeline Type: %ls", *payload.PipelineName);

				Shaders.VFTypes.Add(VFType);
				Shaders.PipelineTypes.Add(PipelineType);
				Shaders.ShaderTypes.Add(nullptr);
			}
			else
			{
				for (const FString& ShaderTypeName : payload.ShaderTypeNames)
				{
					const FShaderType* ShaderType = FShaderType::GetShaderTypeByName(*ShaderTypeName);
					if (ShaderType)
					{
						UE_LOGF(LogShaders, Verbose, "\tShader Type: %ls", *ShaderTypeName);

						Shaders.VFTypes.Add(VFType);
						Shaders.PipelineTypes.Add(nullptr);
						Shaders.ShaderTypes.Add(ShaderType);
					}
				}
			}
		}
	}

	// pass one, cache the coalesced shaders in case there are ordering dependencies in the list
	for (const auto& Entry : CoalescedShadersToCompile)
	{
		UMaterialInterface* MaterialInterface = Entry.Key;
		const FShadersToCompile& Shaders = Entry.Value;
		MaterialInterface->CacheGivenTypesForCooking(Shaders.ShaderPlatform, Shaders.FeatureLevel, Shaders.QualityLevel, Shaders.VFTypes, Shaders.PipelineTypes, Shaders.ShaderTypes);
	}

	// pass two can now run through the shaders in the same order successfully
	for (const auto& Entry : CoalescedShadersToCompile)
	{
		UMaterialInterface* MaterialInterface = Entry.Key;
		const FShadersToCompile& Shaders = Entry.Value;

		FMaterialResource* MaterialResource = MaterialInterface->GetMaterialResource(Shaders.ShaderPlatform, Shaders.QualityLevel);
		if (!MaterialResource)
		{
			// An instance without a static permutation owns no resource; its shaders are its parent's, so there is nothing to collect here.
			UE_LOGF(LogShaders, Display, "%ls has no material resource for this platform and quality level; skipping.", *Shaders.OriginalMaterialName);
			continue;
		}
		check(MaterialResource->GetFeatureLevel() == Shaders.FeatureLevel);
		check(MaterialResource->GetShaderPlatform() == Shaders.ShaderPlatform);
		TArray<FMaterialResource*>& ResourceArray = CompilingResources.Add(Shaders.OriginalMaterialName, TArray<FMaterialResource*>());
		ResourceArray.Add(MaterialResource);
	}

	// Wait for the shader maps of the gathered FMaterialResources only. Waiting for all compilation would also wait for whatever else
	// is compiling, which in an editor can be a long backlog, for example every material that uses a material function that was just edited.
	{
		TArray<FMaterial*> ResourcesToFinish;
		for (const TPair<FString, TArray<FMaterialResource*>>& CompilingPair : CompilingResources)
		{
			ResourcesToFinish.Append(CompilingPair.Value);
		}
		FMaterial::FinishCompilation(TEXT("ODSC request"), ResourcesToFinish);
	}

	// This is heavy handed, but wait until we've set the render thread shader map before proceeding to delete the FMaterialResource below.
	// This is code that should be run on the cooker so shouldn't be a big deal.
	FlushRenderingCommands();

	int32 NumShaders = 0;
	int32 NumShaderPipelines = 0;
	int32 NumShaderMaps = 0;
	for (TMap<FString, TArray<FMaterialResource*> >::TIterator It(CompilingResources); It; ++It)
	{
		TArray<FMaterialResource*>& ResourceArray = It.Value();
		TArray<TRefCountPtr<FMaterialShaderMap> >& OutShaderMapArray = OutShaderMaps.Add(It.Key(), TArray<TRefCountPtr<FMaterialShaderMap> >());

		for (int32 Index = 0; Index < ResourceArray.Num(); Index++)
		{
			FMaterialResource* CurrentResource = ResourceArray[Index];
			FMaterialShaderMap* MaterialShaderMap = CurrentResource->GetGameThreadShaderMap();
			OutShaderMapArray.Add(MaterialShaderMap);

			int32 ThisMaterialNumShaders = 0;
			int32 ThisMaterialNumShaderPipelines = 0;
			MaterialShaderMap->CountNumShaders(ThisMaterialNumShaders, ThisMaterialNumShaderPipelines);

			NumShaders += ThisMaterialNumShaders;
			NumShaderPipelines += ThisMaterialNumShaderPipelines;
			++NumShaderMaps;
		}
	}

	UE_LOGF(LogShaders, Display, "Sending %d shaders, %d pipelines for %d shader maps", NumShaders, NumShaderPipelines, NumShaderMaps);

	// Report errors last to ensure visibility: some messages may have been output during shader compilation
	for (FString& MaterialFailingToLoad : MaterialsFailingToLoad)
	{
		UE_LOGF(LogShaders, Warning, "Failed to load %ls, skipping shader reloading", *MaterialFailingToLoad);
	}
}

void RecompileShadersForRemote(
	FShaderRecompileData& Args,
	const FString& OutputDirectory)
{
	TRACE_CPUPROFILER_EVENT_SCOPE(RecompileShadersForRemote);

	// figure out what shader platforms to recompile
	ITargetPlatformManagerModule* TPM = GetTargetPlatformManager();
	ITargetPlatform* TargetPlatform = TPM->FindTargetPlatform(Args.PlatformName);
	if (TargetPlatform == nullptr)
	{
		UE_LOGF(LogShaders, Display, "Failed to find target platform module for %ls", *Args.PlatformName);
		return;
	}

	const double StartTime = FPlatformTime::Seconds();

	UE_LOGF(LogShaders, Display, "");
	UE_LOGF(LogShaders, Display, "********************************");
	UE_LOGF(LogShaders, Display, "Received compile shader request %ls.", ODSCCmdEnumToString(Args.CommandType));

	const bool bPreviousState = GShaderCompilingManager->IsShaderCompilationSkipped();
	GShaderCompilingManager->SkipShaderCompilation(false);

	TArray<FName> DesiredShaderFormats;
	TargetPlatform->GetAllTargetedShaderFormats(DesiredShaderFormats);

	UE_LOGF(LogShaders, Verbose, "Loading %d materials...", Args.MaterialsToLoad.Num());
	// make sure all materials the client has loaded will be processed
	TArray<UMaterialInterface*> MaterialsToCompile;

	for (int32 Index = 0; Index < Args.MaterialsToLoad.Num(); Index++)
	{
		UE_LOGF(LogShaders, Verbose, "   --> %ls", *Args.MaterialsToLoad[Index]);
		MaterialsToCompile.Add(LoadObject<UMaterialInterface>(nullptr, *Args.MaterialsToLoad[Index]));
	}

	UE_LOGF(LogShaders, Verbose, "  Done!");

	const uint32 StartTotalShadersCompiled = GShaderCompilerStats->GetTotalShadersCompiled();

	// Pick up new changes to shader files
	FlushShaderFileCache();

	// If we have an explicit list of shaders to compile from ODSC just compile those.
	if (Args.ShadersToRecompile.Num() && (Args.MeshMaterialMaps != nullptr))
	{
		TMap<FString, TArray<TRefCountPtr<FMaterialShaderMap>>> CompiledShaderMaps;
		{
			if (!GShaderCompilingManager->AllowForIncompleteShaderMaps())
			{
				UE_LOGF(LogShaders, Warning, "AllowForIncompleteShaderMaps is not set to true, ODSC shaders will most likely not be recompiled");
			}

			// CompileODSCMaterialsForRemoteRecompile will call LoadObjects on the material names but doesn't keep them around. Add a GC guard to ensure we can still get them
			// before they get unloaded, so that the whole chain UMaterial->FMaterial->FMaterialShaderMap is kept intact, and we can merge the next batch of ODSC requests
			FGCScopeGuard NoGCScopeGuard;
			CompileODSCMaterialsForRemoteRecompile(Args.ShadersToRecompile, CompiledShaderMaps, Args.ODSCCustomLoadMaterial);
			if (Args.LoadedMaterialsToRecompile)
			{
				for (auto Iter : CompiledShaderMaps)
				{
					TStrongObjectPtr<UMaterialInterface> MaterialInterface;
					
					if (Args.ODSCCustomLoadMaterial)
					{
						MaterialInterface = TStrongObjectPtr<UMaterialInterface>(Args.ODSCCustomLoadMaterial(Iter.Key));
					}
					else
					{
						MaterialInterface = TStrongObjectPtr<UMaterialInterface>(FindObject<UMaterialInterface>(nullptr, *Iter.Key));
					}

					if (MaterialInterface)
					{
						if (!Args.bPreserveLoadedState)
						{
							ResetLoaders(MaterialInterface->GetPackage());
						}
						Args.LoadedMaterialsToRecompile->Add(MaterialInterface);
					}
					else
					{
						UE_LOGF(LogShaders, Warning, "Failed to find Material %ls. Reloading on the client will be skipped", *Iter.Key);
					}
				}
			}
		}
		SaveShaderMapsForRemote(TargetPlatform, CompiledShaderMaps, Args.MeshMaterialMaps);
	}
	else
	{
		for (int32 FormatIndex = 0; FormatIndex < DesiredShaderFormats.Num(); FormatIndex++)
		{
			// get the shader platform enum
			const EShaderPlatform ShaderPlatform = ShaderFormatToLegacyShaderPlatform(DesiredShaderFormats[FormatIndex]);

			// Only compile for the desired platform if requested
			if (ShaderPlatform == Args.ShaderPlatform || Args.ShaderPlatform == SP_NumPlatforms)
			{
				// A global shader map is rebuilt when it is asked for with another target platform than it was built for.
				// Hosted in an editor the map the editor renders with is kept, so it is asked for with its own target platform, which is none.
				const bool bKeepGlobalShaderMap = Args.bPreserveLoadedState && GGlobalShaderMap[ShaderPlatform] != nullptr;
				const ITargetPlatform* const GlobalShaderMapTargetPlatform = bKeepGlobalShaderMap ? GGlobalShaderTargetPlatform[ShaderPlatform] : TargetPlatform;

				if (Args.CommandType == ODSCRecompileCommand::SingleShader &&
					Args.ShaderTypesToLoad.Len() > 0)
				{
					constexpr bool bSearchAsRegexFilter = true;
					TArray<const FShaderType*> ShaderTypes = FShaderType::GetShaderTypesByFilename(*Args.ShaderTypesToLoad, bSearchAsRegexFilter);
					TArray<const FShaderPipelineType*> ShaderPipelineTypes = FShaderPipelineType::GetShaderPipelineTypesByFilename(*Args.ShaderTypesToLoad, bSearchAsRegexFilter);

					for (const FShaderType* ShaderType : ShaderTypes)
					{
						UE_LOGF(LogShaders, Display, "\t%ls...", ShaderType->GetName());
					}

					UpdateReferencedUniformBufferNames(ShaderTypes, {}, ShaderPipelineTypes);

					CompileGlobalShaderMapForRemote(ShaderTypes, ShaderPipelineTypes, ShaderPlatform, TargetPlatform, GlobalShaderMapTargetPlatform, Args.GlobalShaderMap, Args.ExtraCompilerFlags);
				}
				else if (Args.CommandType == ODSCRecompileCommand::Global ||
						 Args.CommandType == ODSCRecompileCommand::Changed)
				{
					// figure out which shaders are out of date
					TArray<const FShaderType*> OutdatedShaderTypes;
					TArray<const FVertexFactoryType*> OutdatedFactoryTypes;
					TArray<const FShaderPipelineType*> OutdatedShaderPipelineTypes;

					// Explicitly get outdated types for global shaders.
					const FGlobalShaderMap* ShaderMap = GGlobalShaderMap[ShaderPlatform];
					if (ShaderMap)
					{
						ShaderMap->GetOutdatedTypes(OutdatedShaderTypes, OutdatedShaderPipelineTypes, OutdatedFactoryTypes);
					}

					UE_LOGF(LogShaders, Display, "\tFound %d outdated shader types.", OutdatedShaderTypes.Num() + OutdatedShaderPipelineTypes.Num());

					UpdateReferencedUniformBufferNames(OutdatedShaderTypes, OutdatedFactoryTypes, OutdatedShaderPipelineTypes);

					CompileGlobalShaderMapForRemote(OutdatedShaderTypes, OutdatedShaderPipelineTypes, ShaderPlatform, TargetPlatform, GlobalShaderMapTargetPlatform, Args.GlobalShaderMap, Args.ExtraCompilerFlags);
				}

				// we only want to actually compile mesh shaders if a client directly requested it
				if ((Args.CommandType == ODSCRecompileCommand::Material || Args.CommandType == ODSCRecompileCommand::Changed) &&
					Args.MeshMaterialMaps != nullptr)
				{
					TMap<FString, TArray<TRefCountPtr<FMaterialShaderMap>>> CompiledShaderMaps;
					UE::MaterialBuild::CompileMaterialsForRemoteRecompile(MaterialsToCompile, ShaderPlatform, TargetPlatform, CompiledShaderMaps);
					SaveShaderMapsForRemote(TargetPlatform, CompiledShaderMaps, Args.MeshMaterialMaps);
				}

				// save it out so the client can get it (and it's up to date next time), if we were sent a OutputDirectory to put it in
				FString GlobalShaderFilename;
				if (!OutputDirectory.IsEmpty())
				{
					GlobalShaderFilename = SaveGlobalShaderFile(ShaderPlatform, OutputDirectory, TargetPlatform);
				}

				// add this to the list of files to tell the other end about
				if (Args.ModifiedFiles && !GlobalShaderFilename.IsEmpty())
				{
					// need to put it in non-sandbox terms
					FString SandboxPath(GlobalShaderFilename);
					check(SandboxPath.StartsWith(OutputDirectory));
					SandboxPath.ReplaceInline(*OutputDirectory, TEXT("../../../"));
					FPaths::NormalizeFilename(SandboxPath);
					Args.ModifiedFiles->Add(SandboxPath);
				}
			}
		}
	}

	if (!Args.bPreserveLoadedState)
	{
		for (UMaterialInterface* MaterialInterface : MaterialsToCompile)
		{
			if (MaterialInterface)
			{
				ResetLoaders(MaterialInterface->GetPackage());
			}
		}
		GEngine->ForceGarbageCollection(true);
	}

	UE_LOGF(LogShaders, Display, "");
	UE_LOGF(LogShaders, Display, "Compiled %u shaders in %.2f seconds.", GShaderCompilerStats->GetTotalShadersCompiled() - StartTotalShadersCompiled, FPlatformTime::Seconds() - StartTime);

	// Restore compilation state.
	GShaderCompilingManager->SkipShaderCompilation(bPreviousState);
}

void ShutdownShaderCompilers(TConstArrayView<const ITargetPlatform*> TargetPlatforms,
	TConstArrayView<FString> PlatformMetadataDirs)
{
	// Material shader maps received from DDC can export symbols while they are deserialized on other threads.
	StopDeserializingMaterialShaderMapsOnCompletion();

	// Drain pending symbol bucket puts/fetches/touches first so per-format export tasks gated on
	// fetch prerequisites can run to completion before each FShaderSymbolExport::Shutdown finalizes.
	FShaderSymbolsCacheManager::Get().Drain();

	for (int32 PlatformIndex = 0; PlatformIndex < TargetPlatforms.Num(); ++PlatformIndex)
	{
		const ITargetPlatform* TargetPlatform = TargetPlatforms[PlatformIndex];
		const FString& MetadataDir = PlatformMetadataDirs.IsValidIndex(PlatformIndex) ? PlatformMetadataDirs[PlatformIndex] : FString();

		TArray<FName> DesiredShaderFormats;
		TargetPlatform->GetAllTargetedShaderFormats(DesiredShaderFormats);
		for (FName FormatName : DesiredShaderFormats)
		{
			FShaderSymbolExport::Shutdown(FormatName, MetadataDir);
		}
	}

	ResumeDeserializingMaterialShaderMapsOnCompletion();
}

#endif // WITH_EDITOR
