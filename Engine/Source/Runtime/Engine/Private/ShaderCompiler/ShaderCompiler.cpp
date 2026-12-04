// Copyright Epic Games, Inc. All Rights Reserved.

/*=============================================================================
	ShaderCompiler.cpp: Platform independent shader compilations.
=============================================================================*/

#include "ShaderCompiler.h"
#include "Materials/MaterialSharedPrivate.h"
#include "ShaderCompiler/ShaderCompilerInternal.h"
#include "Materials/MaterialTracing.h"
#include "ShaderCompilerPrivate.h"
#include "AsyncCompilationHelpers.h"
#include "AssetCompilingManager.h"
#include "ClearReplacementShaders.h"
#include "ComponentRecreateRenderStateContext.h"
#include "Components/PrimitiveComponent.h"
#include "Cooker/CookDependency.h"
#include "DataDrivenShaderPlatformInfo.h"
#include "DistributedBuildControllerInterface.h"
#include "EditorSupportDelegates.h"
#include "Engine/RendererSettings.h"
#include "Features/IModularFeatures.h"
#include "Interfaces/IShaderFormat.h"
#include "Interfaces/ITargetPlatform.h"
#include "Interfaces/ITargetPlatformManagerModule.h"
#include "Internationalization/LocKeyFuncs.h"
#include "IOS/IOSPlatformProperties.h"
#include "Logging/StructuredLog.h"
#include "Mac/MacPlatformProperties.h"
#include "MaterialShared.h"
#include "MaterialAsyncCacheTracker.h"
#include "Materials/Material.h"
#include "Materials/MaterialBuildData.h"
#include "Materials/MaterialInstance.h"
#include "Misc/ConfigCacheIni.h"
#include "Misc/CoreDelegates.h"
#include "Misc/FeedbackContext.h"
#include "Misc/FileHelper.h"
#include "Misc/MessageDialog.h"
#include "Misc/PackageAccessTracking.h"
#include "Misc/PackageAccessTrackingOps.h"
#include "Misc/QueuedThreadPoolWrapper.h"
#include "Misc/ScopedSlowTask.h"
#include "Modules/ModuleManager.h"
#include "ObjectCacheContext.h"
#include "Materials/MaterialTexturesSamplingCacheRefresh.h"
#include "ProfilingDebugging/CookStats.h"
#include "ProfilingDebugging/DiagnosticTable.h"
#include "ProfilingDebugging/LoadTimeTracker.h"
#include "ProfilingDebugging/StallDetector.h"
#include "RenderUtils.h"
#include "SceneInterface.h"
#include "SceneManagement.h"
#include "Serialization/CompactBinaryWriter.h"
#include "Serialization/MemoryReader.h"
#include "Serialization/NameAsStringProxyArchive.h"
#include "ShaderCodeLibrary.h"
#include "ShaderCompileWorkerUtil.h"
#include "ShaderDiagnostics.h"
#include "ShaderPlatformCachedIniValue.h"
#include "ShaderPlatformConfig.h"
#include "ShaderSerialization.h"
#include "ShaderSymbolExport.h"
#include "StaticBoundShaderState.h"
#include "StereoRenderUtils.h"
#include "Tasks/Task.h"
#include "UObject/DevObjectVersion.h"
#include "UObject/UObjectIterator.h"
#include "Math/UnitConversion.h"
#include "UnrealEngine.h"
#include "ColorManagement/ColorSpace.h"

#include "SceneTexturesConfig.h"
#include "PSOPrecacheMaterial.h"
#include "PSOPrecacheSettings.h"

#if WITH_EDITOR
#include "Serialization/ArchiveSavePackageDataBuffer.h"
#include "UObject/UObjectGlobals.h"
#include "DerivedDataCache.h"
#include "DerivedDataRequestOwner.h"
#include "ShaderCacheSandbox.h"
#include "TextureCompiler.h"
#include "Rendering/StaticLightingSystemInterface.h"
#include "DirectoryWatcherModule.h"
#include "IDirectoryWatcher.h"
#endif

#if WITH_ODSC
#include "ODSC/ODSCManager.h"
#include "UnrealEngine.h"
#endif

#include <type_traits>

#define LOCTEXT_NAMESPACE "ShaderCompiler"

static TAutoConsoleVariable<bool> CVarRecompileShadersOnSave(
	TEXT("r.ShaderCompiler.RecompileShadersOnSave"),
	false,
	TEXT("When enabled, the editor will attempt to recompile any shader files that have changed when saved.  Useful for iterating on shaders in the editor.\n")
	TEXT("Default: false"),
	ECVF_ReadOnly);

static TAutoConsoleVariable<bool> CVarMaterialLogErrorOnFailure(
	TEXT("r.MaterialLogErrorOnFailure"),
	false,
	TEXT("When enabled, when a material fails to translate it will issue an Error instead of a Warning.\n")
	TEXT("Default: false"),
	ECVF_RenderThreadSafe);

static TAutoConsoleVariable<bool> CVarMaterialInstanceLogErrorOnFailure(
	TEXT("r.MaterialInstanceLogErrorOnFailure"),
	false,
	TEXT("When enabled, when a material instance fails to translate it will issue an Error instead of a Warning.\n")
	TEXT("Default: false"),
	ECVF_RenderThreadSafe);

static TAutoConsoleVariable<bool> CVarMaterialShaderCompileLogErrorOnFailure(
	TEXT("r.MaterialShaderCompileLogErrorOnFailure"),
	false,
	TEXT("When enabled, when shader compile jobs for a material or material instance fail it will issue an Error instead of a Warning.\n")
	TEXT("Default: false"),
	ECVF_RenderThreadSafe);

bool ShouldMaterialLogErrorOnFailure()
{
	return CVarMaterialLogErrorOnFailure.GetValueOnAnyThread();
}

bool ShouldMaterialInstanceLogErrorOnFailure()
{
	return CVarMaterialInstanceLogErrorOnFailure.GetValueOnAnyThread();
}

bool ShouldMaterialShaderCompileLogErrorOnFailure()
{
	return CVarMaterialShaderCompileLogErrorOnFailure.GetValueOnAnyThread();
}


#if WITH_EDITOR
/** Blocks until all in-flight async material shader-map DDC key validations complete, asserting on any mismatch. */
void WaitForPendingMaterialShaderMapDDCKeyValidations();
#endif

const FGuid& GetMaterialShaderMapDDCGuid()
{
	static FGuid MaterialShaderMapDDCGuid = FDevSystemGuids::GetSystemGuid(FDevSystemGuids::Get().MATERIALSHADERMAP_DERIVEDDATA_VER);
	return MaterialShaderMapDDCGuid;
}


#if WITH_EDITOR
static bool CheckSingleJob(const FShaderCompileJob& SingleJob, TArray<FString>& OutErrors)
{
	if (SingleJob.bSucceeded)
	{
		checkf(SingleJob.Output.ShaderCode.GetShaderCodeSize() > 0, TEXT("Abnormal shader code size for a successful job: %d bytes"), SingleJob.Output.ShaderCode.GetShaderCodeSize());
	}

	bool bSucceeded = SingleJob.bSucceeded;

	if (SingleJob.Key.ShaderType)
	{
		// Allow the shader validation to fail the compile if it sees any parameters bound that aren't supported.
		const bool bValidationResult = SingleJob.Key.ShaderType->ValidateCompiledResult(
			(EShaderPlatform)SingleJob.Input.Target.Platform,
			SingleJob.Output.ParameterMap,
			OutErrors);
		bSucceeded = bValidationResult && bSucceeded;
	}

	if (SingleJob.Key.VFType)
	{
		const int32 OriginalNumErrors = OutErrors.Num();

		// Allow the vertex factory to fail the compile if it sees any parameters bound that aren't supported
		SingleJob.Key.VFType->ValidateCompiledResult((EShaderPlatform)SingleJob.Input.Target.Platform, SingleJob.Output.ParameterMap, OutErrors);

		if (OutErrors.Num() > OriginalNumErrors)
		{
			bSucceeded = false;
		}
	}

	return bSucceeded;
};
#endif // WITH_EDITOR

FShaderCompilingManager* GShaderCompilingManager = nullptr;

FShaderCompilingManager::FShaderCompilingManager()
	: Notification(MakeUnique<FAsyncCompilationNotification>(GetAssetNameFormat()))
{
	if (!AllowShaderCompiling())
	{
		return;
	}

	GConfig->SetBool(TEXT("/Script/UnrealEd.UnrealEdOptions"), TEXT("UsingXGE"), FindShaderCompilingThread(EShaderCompilerWorkerType::Distributed) != nullptr, GEditorIni);

	FAssetCompilingManager::Get().RegisterManager(this);

#if WITH_EDITOR
	static const bool bAllowShaderRecompileOnSave = CVarRecompileShadersOnSave.GetValueOnAnyThread();
	if (bAllowShaderRecompileOnSave)
	{
		if (IDirectoryWatcher* DirectoryWatcher = FModuleManager::LoadModuleChecked<FDirectoryWatcherModule>(TEXT("DirectoryWatcher")).Get())
		{
			// Handle if we are watching a directory for changes.
			{
				UE_LOGF(LogShaderCompilers, Display, "Register directory watchers for shader files.");

				const TMap<FString, FString>& ShaderSourceDirectoryMappings = AllShaderSourceDirectoryMappings();

				DirectoryWatcherHandles.Reserve(ShaderSourceDirectoryMappings.Num());

				for (const auto& It : ShaderSourceDirectoryMappings)
				{
					FString DirectoryToWatch = It.Value;
					if (FPaths::IsRelative(DirectoryToWatch))
					{
						DirectoryToWatch = FPaths::ConvertRelativePathToFull(DirectoryToWatch);
					}

					FDelegateHandle& DirectoryWatcherHandle = DirectoryWatcherHandles.Add(DirectoryToWatch, FDelegateHandle());

					DirectoryWatcher->RegisterDirectoryChangedCallback_Handle(
						DirectoryToWatch,
						IDirectoryWatcher::FDirectoryChanged::CreateLambda([](const TArray<FFileChangeData>& InFileChangeDatas) {

							TRACE_CPUPROFILER_EVENT_SCOPE(HandleDirectoryChanged);

							if (!bAllowShaderRecompileOnSave)
							{
								return;
							}

							TArray<FString> ChangedShaderFiles;
							for (const FFileChangeData& It : InFileChangeDatas)
							{
								if (It.Filename.EndsWith(TEXT(".usf")) || It.Filename.EndsWith(TEXT(".ush")) || It.Filename.EndsWith(TEXT(".h")))
								{
									UE_LOGF(LogShaderCompilers, Display, "Detected change on %ls", *It.Filename);

									ChangedShaderFiles.AddUnique(It.Filename);
								}
							}

							if (ChangedShaderFiles.Num())
							{
								// Mappings from:
								// Key:   /Engine to
								// Value: ../../../Engine/Shaders
								const TMap<FString, FString>& ShaderSourceDirectoryMappings = AllShaderSourceDirectoryMappings();

								FString RemappedShaderFileName;
								for (const auto& It : ShaderSourceDirectoryMappings)
								{
									// ChangedShaderFiles will be of format: ../../../Engine/Shaders/Private/PostProcessGBufferHints.usf
									if (ChangedShaderFiles[0].StartsWith(It.Value))
									{
										// Change from relative path to Engine absolute path.
										// i.e. change `../../../Engine/Shaders/Private/PostProcessGBufferHints.usf` to `/Engine/Shaders/Private/PostProcessGBufferHints.usf`
										RemappedShaderFileName = ChangedShaderFiles[0].Replace(*It.Value, *It.Key);
									}
								}

								// Issue a `recompileshaders /Engine/Shaders/Private/PostProcessGBufferHints.usf` command, which will just compile that shader source file.
								RecompileShaders(*RemappedShaderFileName, *GLog);

								UE_LOGF(LogShaderCompilers, Display, "Ready for new shader file changes");
							}
						}),
						DirectoryWatcherHandle);

					if (DirectoryWatcherHandle.IsValid())
					{
						UE_LOGF(LogShaderCompilers, Display, "Watching %ls -> %ls", *It.Key, *DirectoryToWatch);
					}
					else
					{
						UE_LOGF(LogShaderCompilers, Error, "Failed to set up directory watcher %ls -> %ls", *It.Key, *DirectoryToWatch);
					}
				}
			}
		}
	}
#endif // WITH_EDITOR
}

FShaderCompilingManager::~FShaderCompilingManager()
{
#if WITH_EDITOR
	// Pending material caches hold DDC requests, which must be cancelled before the DDC is torn down.
	FMaterialAsyncCacheTracker::Get().Shutdown();
#endif

	// we never initialized, so nothing to do
	if (!AllowShaderCompiling())
	{
		return;
	}

	StopThreads();

#if WITH_EDITOR
	const bool bAllowShaderRecompileOnSave = CVarRecompileShadersOnSave.GetValueOnAnyThread();
	if (bAllowShaderRecompileOnSave)
	{
		if (IDirectoryWatcher* DirectoryWatcher = FModuleManager::LoadModuleChecked<FDirectoryWatcherModule>(TEXT("DirectoryWatcher")).Get())
		{
			for (const auto& It : DirectoryWatcherHandles)
			{
				DirectoryWatcher->UnregisterDirectoryChangedCallback_Handle(It.Key, It.Value);
			}
		}
	}
#endif // WITH_EDITOR

	FAssetCompilingManager::Get().UnregisterManager(this);
}

FName FShaderCompilingManager::GetStaticAssetTypeName()
{
	return TEXT("UE-Shader");
}

FName FShaderCompilingManager::GetAssetTypeName() const
{
	return GetStaticAssetTypeName();
}

FTextFormat FShaderCompilingManager::GetAssetNameFormat() const
{
	return LOCTEXT("ShaderNameFormat", "{0}|plural(one=Shader,other=Shaders)");
}

TArrayView<FName> FShaderCompilingManager::GetDependentTypeNames() const
{
#if WITH_EDITOR
	static FName DependentTypeNames[] = 
	{
		// Texture can require materials to be updated,
		// they should be processed first to avoid unecessary material updates.
		FTextureCompilingManager::GetStaticAssetTypeName() 
	};
	return TArrayView<FName>(DependentTypeNames);
#else
	return TArrayView<FName>();
#endif	
}

int32 FShaderCompilingManager::GetNumRemainingAssets() const
{
	// Currently, jobs are difficult to track but the purpose of the GetNumRemainingAssets function is to never return 0
	// if there are still shaders that have not had their primitives updated on the render thread.
	// So we track jobs first and when everything is finished compiling but are still lying around in other structures
	// waiting to be further processed, we show those numbers and ultimately we always return 1 unless IsCompiling() is false.
	return FMath::Max3(GetNumRemainingJobs() + GetNumPendingMaterialCaches(), ShaderMapJobs.Num() + PendingFinalizeShaderMaps.Num(), IsCompiling() ? 1 : 0);
}

int32 FShaderCompilingManager::GetNumPendingMaterialCaches() const
{
#if WITH_EDITOR
	return FMaterialAsyncCacheTracker::Get().GetNumPending();
#else
	return 0;
#endif
}

void FShaderCompilingManager::ProcessAsyncResults(float TimeSlice, bool bBlockOnGlobalShaderCompletion)
{
#if WITH_EDITOR
	// Finish the material caches whose asynchronous work completed since the last call.
	FMaterialAsyncCacheTracker::Get().ProcessReady();
#endif

	FShaderCompileJobManager::ProcessAsyncResults(TimeSlice, bBlockOnGlobalShaderCompletion);
}

void FShaderCompilingManager::ProcessAsyncResults(bool bLimitExecutionTime, bool bBlockOnGlobalShaderCompletion)
{
#if WITH_EDITOR
	// Finish the material caches whose asynchronous work completed since the last call.
	FMaterialAsyncCacheTracker::Get().ProcessReady();
#endif

	FShaderCompileJobManager::ProcessAsyncResults(bLimitExecutionTime, bBlockOnGlobalShaderCompletion);
}

void FShaderCompilingManager::ProcessAsyncTasks(bool bLimitExecutionTime)
{
	ProcessAsyncResults(bLimitExecutionTime, false);
}

void FShaderCompilingManager::ProcessAsyncTasks(const AssetCompilation::FProcessAsyncTaskParams& Params)
{
	// Shader compilations are not required for PIE to begin.
	if (Params.bPlayInEditorAssetsOnly)
	{
		return;
	}

	ProcessAsyncResults(Params.bLimitExecutionTime, false);
}

namespace
{
	void PropagateGlobalShadersToAllPrimitives()
	{
		// Re-register everything to work around FShader lifetime issues - it currently lives and dies with the
		// shadermap it is stored in, while cached MDCs can reference its memory. Re-registering will
		// re-create the cache.
		TRACE_CPUPROFILER_EVENT_SCOPE(PropagateGlobalShadersToAllPrimitives);

		FObjectCacheContextScope ObjectCacheScope;
		TSet<FSceneInterface*> ScenesToUpdate;
		TIndirectArray<FComponentRecreateRenderStateContext> ComponentContexts;
		for (IPrimitiveComponent* PrimitiveComponentInterface : ObjectCacheScope.GetContext().GetPrimitiveComponents())
		{
			if (PrimitiveComponentInterface->IsRenderStateCreated())
			{
				ComponentContexts.Add(new FComponentRecreateRenderStateContext(PrimitiveComponentInterface, &ScenesToUpdate));
#if WITH_EDITOR
				if (UPrimitiveComponent* PrimitiveComponent = PrimitiveComponentInterface->GetUObject<UPrimitiveComponent>())
				{
					if (PrimitiveComponent->HasValidSettingsForStaticLighting(false))
					{
						FStaticLightingSystemInterface::OnPrimitiveComponentUnregistered.Broadcast(PrimitiveComponent);
						FStaticLightingSystemInterface::OnPrimitiveComponentRegistered.Broadcast(PrimitiveComponent);
					}
				}
#endif
			}
		}

		UpdateAllPrimitiveSceneInfosForScenes(ScenesToUpdate);
		ComponentContexts.Empty();
		UpdateAllPrimitiveSceneInfosForScenes(ScenesToUpdate);
	}
}

void FShaderCompilingManager::ProcessCompiledShaderMaps(
	TMap<int32, FShaderMapFinalizeResults>& CompiledShaderMaps, 
	float TimeBudget)
{
	// never process anything if not allowed, just in case
	if (!AllowShaderCompiling())
	{
		return;
	}

#if WITH_EDITOR
	TRACE_CPUPROFILER_EVENT_SCOPE(FShaderCompilingManager::ProcessCompiledShaderMaps);
	// The shader maps finished here are not build inputs of the package in scope.
	UE_COOK_DISABLE_PACKAGE_ACCESS_TRACKING_SCOPED();

	TMap<TRefCountPtr<FMaterial>, TRefCountPtr<FMaterialShaderMap>> MaterialsToUpdate;
	TArray<TRefCountPtr<FMaterial>> MaterialsToReleaseCompilingId;

	// Process compiled shader maps in FIFO order, in case a shader map has been enqueued multiple times,
	// Which can happen if a material is edited while a background compile is going on
	for (TMap<int32, FShaderMapFinalizeResults>::TIterator ShaderMapResultIter(CompiledShaderMaps); ShaderMapResultIter; ++ShaderMapResultIter)
	{
		const uint32 CompilingId = ShaderMapResultIter.Key();

		FShaderMapFinalizeResults& CompileResults = ShaderMapResultIter.Value();
		TArray<FShaderCommonCompileJobPtr>& FinishedJobs = CompileResults.FinishedJobs;

		if (CompileResults.bSkipResultProcessing)
		{
			{
				FScopeLock Lock(&CompileQueueSection);
				for (FShaderCommonCompileJobPtr& Job : FinishedJobs)
				{
					ReleaseJob(Job);
				}
			}
			ShaderMapResultIter.RemoveCurrent();
			continue;
		}

		TRefCountPtr<FMaterialShaderMap> CompilingShaderMap = FMaterialShaderMap::FindCompilingShaderMap(CompilingId);

		if (CompilingShaderMap)
		{
			TArray<TRefCountPtr<FMaterial>>& MaterialDependencies = CompilingShaderMap->CompilingMaterialDependencies;
			FShaderDiagnosticInfo ErrorInfo(FinishedJobs);

			bool bSuccess = true;
			for (int32 JobIndex = 0; JobIndex < FinishedJobs.Num(); JobIndex++)
			{
				FShaderCommonCompileJob& CurrentJob = *FinishedJobs[JobIndex];

				if (FShaderCompileJob* SingleJob = CurrentJob.GetSingleShaderJob())
				{
					const bool bCheckSucceeded = CheckSingleJob(*SingleJob, ErrorInfo.UniqueErrors);
					bSuccess = bCheckSucceeded && bSuccess;
				}
				else if (FShaderPipelineCompileJob* PipelineJob = CurrentJob.GetShaderPipelineJob())
				{
					for (int32 Index = 0; Index < PipelineJob->StageJobs.Num(); ++Index)
					{
						const bool bCheckSucceeded = CheckSingleJob(*PipelineJob->StageJobs[Index], ErrorInfo.UniqueErrors);
						bSuccess = PipelineJob->StageJobs[Index]->bSucceeded && bCheckSucceeded && bSuccess;
					}
				}
				else
				{
					checkf(0, TEXT("FShaderCommonCompileJob::Type=%d is not a valid type for a shader compile job"), (int32)CurrentJob.Type);
				}
			}

			if (bSuccess)
			{
				int32 JobIndex = 0;
				if (FinishedJobs.Num() > 0)
				{
					CompilingShaderMap->ProcessCompilationResults(FinishedJobs, JobIndex, TimeBudget);
					{
						FScopeLock Lock(&CompileQueueSection);
						for (int32 i = 0; i < JobIndex; ++i)
						{
							ReleaseJob(FinishedJobs[i]);
						}
					}
					FinishedJobs.RemoveAt(0, JobIndex);
				}
			}

			if (!bSuccess || FinishedJobs.Num() == 0)
			{
				ShaderMapResultIter.RemoveCurrent();
			}

			FMaterialShaderMap* ShaderMapToUseForRendering = nullptr;

			int32 NumIncompleteMaterials = 0;
			int32 MaterialIndex = 0;
			
			FMaterial* SingleMaterial = MaterialDependencies.Num() > 0 ? MaterialDependencies[0].GetReference() : nullptr;
			bool bRequiredComplete = false;

			while (MaterialIndex < MaterialDependencies.Num())
			{
				FMaterial* Material = MaterialDependencies[MaterialIndex];
				UE_COOK_STORE_LOGS_ON_PACKAGE_SCOPED(Material->GetOwnerFName());
				check(Material->GetGameThreadCompilingShaderMapId() == CompilingShaderMap->GetCompilingId());
				bRequiredComplete |= Material->IsRequiredComplete();

				//Material->RemoveOutstandingCompileId(ShaderMap->CompilingId);

				bool bReleaseCompilingId = false;

				// Only process results that still match the ID which requested a compile
				// This avoids applying shadermaps which are out of date and a newer one is in the async compiling pipeline
				if (Material->GetMaterialId() != CompilingShaderMap->GetShaderMapId().BaseMaterialId)
				{
					bReleaseCompilingId = true;
				}
				else if (bSuccess)
				{
					bool bIsComplete = CompilingShaderMap->IsComplete(Material, true) && (CompilingShaderMap->CompilingMaterialNumExternalDependencies == 0);

					// If running a cook, only process complete shader maps, as there's no rendering of partially complete shader maps to worry about.
					if (bIsComplete || IsRunningCookCommandlet() == false || bAllowForIncompleteShaderMaps)
					{
						if (Material->IsUsedForMaterialStats())
						{
							Material->SetGameThreadShaderMapForStats(CompilingShaderMap->AcquireFinalizedClone());
							Material->NotifyCompilationFinished();
						}
						else
						{
							if (ShaderMapToUseForRendering == nullptr)
							{
								// Make a clone of the compiling shader map to use for rendering
								// This will allow rendering to proceed with the clone, while async compilation continues to potentially update the compiling shader map
								double StartTime = FPlatformTime::Seconds();
								ShaderMapToUseForRendering = CompilingShaderMap->AcquireFinalizedClone();
								TimeBudget -= (FPlatformTime::Seconds() - StartTime);
							}

							MaterialsToUpdate.Add(Material, ShaderMapToUseForRendering);
						}
					}

					if (bIsComplete)
					{
						bReleaseCompilingId = true;
					}
					else
					{
						++NumIncompleteMaterials;
					}

					if (ErrorInfo.UniqueWarnings.Num() > 0)
					{
						const FName ShaderPlatformName = LegacyShaderPlatformToShaderFormat(CompilingShaderMap->GetShaderPlatform());
						if (ShouldShowShaderWarnings())
						{
							UE_LOGF(LogShaderCompilers, Warning, "Warnings while compiling Material %ls for platform %ls:",
								*Material->GetDebugName(), *ShaderPlatformName.ToString());
						}
						else
						{
							UE_LOGF(LogShaderCompilers, Display, "Diagnostic messages while compiling Material %ls for platform %ls:",
								*Material->GetDebugName(), *ShaderPlatformName.ToString());
						}

						for (const FString& UniqueWarning : ErrorInfo.UniqueWarnings)
						{
							// Use structured logs to avoid build machine string matching heuristic that will cause a cook to fail
							if (ShouldShowShaderWarnings())
							{
								UE_LOGFMT(LogShaderCompilers, Warning, "  {DiagnosticMessage}", UniqueWarning);
							}
							else
							{
								UE_LOGFMT(LogShaderCompilers, Display, "  {DiagnosticMessage}", UniqueWarning);
							}
						}
					}
				}
				else
				{
					bReleaseCompilingId = true;
					// Propagate error messages
					Material->CompileErrors = ErrorInfo.UniqueErrors;
					// Shader compiler errors have no owning expression, so pair each with a null entry as the translator does.
					Material->ErrorExpressions.Init(nullptr, Material->CompileErrors.Num());

					MaterialsToUpdate.Add(Material, nullptr);

					// When compilation is skipped no shader map can ever complete, so every material "fails" with nothing to
					// report; the material has no shaders rather than having failed to produce them. A job which genuinely
					// failed to preprocess in this mode still has diagnostics, and is still reported (and fatal) as usual.
					const bool bSkippedNotFailed = ShaderCompiler::IsPreprocessOnlyEnabled() && ErrorInfo.UniqueErrors.IsEmpty();
					if (!bSkippedNotFailed)
					{
						if (Material->IsDefaultMaterial())
						{
							FString ErrorString = FString::Printf(TEXT("Failed to compile default material %s!\n"), *Material->GetBaseMaterialPathName());

							// Log the errors unsuppressed before the fatal error, so it's always obvious from the log what the compile error was
							for (const FString& UniqueError : ErrorInfo.UniqueErrors)
							{
								ErrorString += FString::Printf(TEXT("%s\n\n"), *UniqueError);
							}

							if (AreShaderErrorsFatal())
							{
								// Assert if a default material could not be compiled, since there will be nothing for other failed materials to fall back on.
								UE_LOGF(LogShaderCompilers, Fatal, "\n%ls", *ErrorString);
							}
							else
							{
								UE_LOGF(LogShaderCompilers, Error, "\n%ls", *ErrorString);
							}
						}

						FString ErrorString = FString::Printf(TEXT("Failed to compile Material %s for platform %s, Default Material will be used in game.\n"),
							*Material->GetDebugName(), *LegacyShaderPlatformToShaderFormat(CompilingShaderMap->GetShaderPlatform()).ToString());

						for (const FString& UniqueError : ErrorInfo.UniqueErrors)
						{
							ErrorString += FString::Printf(TEXT("%s\n"), *UniqueError);
						}

						// Use structured logs to avoid build machine string matching heuristic that will cause a cook to fail
						if (ShouldMaterialShaderCompileLogErrorOnFailure())
						{
							UE_LOGFMT(LogShaderCompilers, Error, "{DiagnosticMessage}", ErrorString);
						}
						else
						{
							UE_LOGFMT(LogShaderCompilers, Warning, "{DiagnosticMessage}", ErrorString);
						}
					}
				}

				if (bReleaseCompilingId)
				{
					check(Material->GameThreadCompilingShaderMapId != 0u);
					Material->GameThreadCompilingShaderMapId = 0u;
					Material->GameThreadPendingCompilerEnvironment.SafeRelease();
					MaterialDependencies.RemoveAt(MaterialIndex);
					if (MaterialDependencies.Num() == 0 && CompilingShaderMap->CompilingMaterialNumExternalDependencies == 0)
					{
						CompilingShaderMap->ReleaseCompilingId();
					}
					MaterialsToReleaseCompilingId.Add(Material);
				}
				else
				{
					++MaterialIndex;
				}
			}

			if (NumIncompleteMaterials == 0 && (IsMaterialMapDDCEnabled() || bRequiredComplete))
			{
				CompilingShaderMap->bCompiledSuccessfully = bSuccess;
				CompilingShaderMap->bCompilationFinalized = true;
				if (ShaderMapToUseForRendering)
				{
					// ShaderMapToUseForRendering is only initialized inside the loop over material dependencies,
					// so it's safe to assume that SingleMaterial has been set (a material is needed to construct 
					// the FMaterialShaderParameters struct which is in turn needed to build the DDC key).
					check(SingleMaterial != nullptr);
					ShaderMapToUseForRendering->bCompiledSuccessfully = true;
					ShaderMapToUseForRendering->bCompilationFinalized = true;
					if (ShaderMapToUseForRendering->bIsPersistent)
					{
						ShaderMapToUseForRendering->SaveToDerivedDataCache(FConservativeShaderParameters(SingleMaterial));
					}
				}

				CompilingShaderMap->ReleaseCompilingId();
			}

			if (TimeBudget < 0)
			{
				break;
			}
		}
		else
		{
			if (CompilingId == GlobalShaderMapId)
			{
				ProcessCompiledGlobalShaders(FinishedJobs);
				PropagateGlobalShadersToAllPrimitives();
			}

			// ShaderMap was removed from compiling list or is being used by another type of shader map which is maintaining a reference
			// to the results, either way the job can be released
			{
				FScopeLock Lock(&CompileQueueSection);
				for (FShaderCommonCompileJobPtr& Job : FinishedJobs)
				{
					ReleaseJob(Job);
				}
			}
			ShaderMapResultIter.RemoveCurrent();
		}
	}

	if (MaterialsToReleaseCompilingId.Num() > 0)
	{
		ENQUEUE_RENDER_COMMAND(ReleaseCompilingShaderMapIds)([MaterialsToReleaseCompilingId = MoveTemp(MaterialsToReleaseCompilingId)](FRHICommandListImmediate& RHICmdList)
		{
			for (FMaterial* Material : MaterialsToReleaseCompilingId)
			{
				check(Material->RenderingThreadCompilingShaderMapId != 0u);
				Material->RenderingThreadCompilingShaderMapId = 0u;
				Material->RenderingThreadPendingCompilerEnvironment.SafeRelease();
			}
		});
	}

	if (MaterialsToUpdate.Num() > 0)
	{
		uint64 MaterialUpdateID = 0;
		IF_RENDER_TRACING_ENABLED(MaterialUpdateID = RenderTracing::BeginMaterialUpdate(RenderTracing::EMaterialUpdateSource::ShaderCompile, 0));

		FMaterial::SetShaderMapsOnMaterialResources(MaterialsToUpdate, MaterialUpdateID);

		for (const auto& It : MaterialsToUpdate)
		{
			It.Key->NotifyCompilationFinished();
		}

		if (FApp::CanEverRender())
		{
			// This empties MaterialsToUpdate, see the comment inside the function for the reason.
			PropagateMaterialChangesToPrimitives(MaterialsToUpdate, MaterialUpdateID);

			FEditorSupportDelegates::RedrawAllViewports.Broadcast();
		}
	}

	UpdateNumRemainingAssets();
#endif // WITH_EDITOR
}

void FShaderCompilingManager::PropagateMaterialChangesToPrimitives(TMap<TRefCountPtr<FMaterial>, TRefCountPtr<FMaterialShaderMap>>& MaterialsToUpdate, uint64 MaterialUpdateID)
{
	// don't perform any work if no compiling
	if (!AllowShaderCompiling())
	{
		return;
	}

	TArray<UMaterialInterface*> UpdatedMaterials;
	for (TMap<TRefCountPtr<FMaterial>, TRefCountPtr<FMaterialShaderMap>>::TConstIterator MaterialIt(MaterialsToUpdate); MaterialIt; ++MaterialIt)
	{
		FMaterial* UpdatedMaterial = MaterialIt.Key();
		UpdatedMaterials.Add(UpdatedMaterial->GetMaterialInterface());
	}

	PropagateMaterialInterfaceChangesToPrimitives(UpdatedMaterials, MaterialUpdateID);

	// Recreating the render state for the primitives may end up recreating the material resources if some materials are missing some usage flags.
	// For example, if some materials are not marked as used with static lighting and we build lightmaps, UMaterialInstance::CheckMaterialUsage
	// will catch the problem and try to set the flag. However, since MaterialsToUpdate stores smart pointers, the material resources will have
	// a refcount of 2, so the FMaterial destructor will trigger a check failure because the refcount doesn't reach 0. Empty this map before
	// recreating the render state to allow resources to be deleted cleanly.
	MaterialsToUpdate.Empty();
}

void FShaderCompilingManager::PropagateMaterialInterfaceChangesToPrimitives(TArrayView<UMaterialInterface*> UpdatedMaterials, uint64 MaterialUpdateID)
{
	// don't perform any work if no compiling
	if (!AllowShaderCompiling())
	{
		return;
	}

	FObjectCacheContextScope ObjectCacheScope;
	{
		TRACE_CPUPROFILER_EVENT_SCOPE(FShaderCompilingManager::PropagateMaterialChangesToPrimitives);

#if UE_RENDER_TRACING_ENABLED
		TArray<UMaterialInterface*> TracedUsedMaterials;
#endif

		// Texture sampling caches built before these shader maps were complete used an empty or partial texture list
		// (GetUsedTextures reads the shader map uniform expressions). Rebuild the stale caches of the updated materials
		// and of the material instances depending on them before the primitives below re-register with the streamer.
		// Always reported, so the inputs generation also advances while the refresh is disabled.
		{
			TArray<UMaterialInterface*> AffectedMaterials;
			if (UE::MaterialInterface::Private::IsTexturesSamplingCacheRefreshEnabled() && UE::MaterialInterface::Private::HasStaleTexturesSamplingCaches())
			{
				TArray<UMaterialInterface*> ValidUpdatedMaterials = UpdatedMaterials.FilterByPredicate([](const UMaterialInterface* Material) { return Material != nullptr; });
				for (UMaterialInterface* AffectedMaterial : ObjectCacheScope.GetContext().GetMaterialsAffectedByMaterials(ValidUpdatedMaterials))
				{
					AffectedMaterials.Add(AffectedMaterial);
				}
			}
			UE::MaterialInterface::Private::OnTexturesSamplingCacheInputsChanged(AffectedMaterials);
		}

		for (IPrimitiveComponent* PrimitiveComponent : ObjectCacheScope.GetContext().GetPrimitivesAffectedByMaterials(UpdatedMaterials))
		{
			IF_RENDER_TRACING_ENABLED(RenderTracing::MaterialUpdateComponentDirtied(MaterialUpdateID, *PrimitiveComponent, TracedUsedMaterials));
			PrimitiveComponent->MarkRenderStateDirty();
		}
	}
}


/**
 * Shutdown the shader compile manager
 * this function should be used when ending the game to shutdown shader compile threads
 * will not complete current pending shader compilation
 */
void FShaderCompilingManager::Shutdown()
{
	// Shutdown has been moved to the destructor because the shader compiler lifetime is expected to
	// be longer than other asset compilers, otherwise niagara compilations might get stuck.
}

void FShaderCompilingManager::FinishAllCompilation()
{
	// No-op if nothing changed since last call, but required at the beginning for LastNumRemainingAssets to
	// be updated so that the subsequent call can notice that where was something to compile and the amount is back to 0.
	UpdateNumRemainingAssets();

#if WITH_EDITOR
	// This is here for backward compatibility since textures are most probably expected to be ready too.
	FTextureCompilingManager::Get().FinishAllCompilation();
#endif

#if WITH_EDITOR
	// Materials still waiting to finish caching have no shader map yet. Finish them first so callers waiting on all compilation see them.
	FMaterialAsyncCacheTracker::Get().FinishAll();
#endif

	FShaderCompileJobManager::FinishAllCompilation();

	UpdateNumRemainingAssets();

#if WITH_EDITOR
	// Join any async material shader-map DDC key validations kicked off during DDC loads; asserts on mismatch.
	WaitForPendingMaterialShaderMapDDCKeyValidations();
#endif
}

const TCHAR* FShaderCompilingManager::GetCompilingShaderMapName(int32 ShaderMapId, bool& bOutSpecialEngineMaterial) const
{
#if WITH_EDITOR
	if (const FMaterialShaderMap* ShaderMap = FMaterialShaderMap::FindCompilingShaderMap(ShaderMapId))
	{
		for (const FMaterial* Material : ShaderMap->CompilingMaterialDependencies)
		{
			if (Material->IsSpecialEngineMaterial())
			{
				bOutSpecialEngineMaterial = true;
				break;
			}
		}
		return ShaderMap->GetFriendlyName();
	}
#endif
	return nullptr;
}

int64 FShaderCompilingManager::GetQueuedAssetMemory() const
{
	FQueuedThreadPoolWrapper* AssetThreadPool = static_cast<FQueuedThreadPoolWrapper*>(FAssetCompilingManager::Get().GetThreadPool());
	return AssetThreadPool ? AssetThreadPool->GetEstimatedMemory() : 0;
}

bool ShouldCompileODSCOnlyShaders()
{
#if WITH_EDITOR
	static const bool bIsODSCEditor = !IsMaterialMapDDCEnabled();
	return bIsODSCEditor;
#elif WITH_ODSC
	static const bool bIsODSCClient = FODSCManager::IsODSCActive();
	return bIsODSCClient;
#else
	return false;
#endif
}

void FShaderCompilingManager::UpdateNumRemainingAssets()
{
	if (IsInGameThread())
	{
		const int32 NumRemainingAssets = GetNumRemainingAssets();
		if (LastNumRemainingAssets != NumRemainingAssets)
		{
			if (NumRemainingAssets == 0)
			{
				// This is important to at least broadcast once we reach 0 remaining assets
				// even if we don't have any UObject to report because some listener are only 
				// interested to be notified when the number of async compilation reaches 0.
				FAssetCompilingManager::Get().OnAssetPostCompileEvent().Broadcast({});
			}

			LastNumRemainingAssets = NumRemainingAssets;
			Notification->Update(NumRemainingAssets);
		}
	}
}

static bool ParseShaderCompilerFlags(const TCHAR* InFlagsString, FShaderCompilerFlags& OutCompilerFlags)
{
	if (!InFlagsString || *InFlagsString == TEXT('\0'))
	{
		return false;
	}

	TStringBuilder<4096> UnknownFlagNameList;

	FString NextFlagArg;
	while (FParse::Token(InFlagsString, NextFlagArg, false, TEXT('+')))
	{
		ECompilerFlags NextFlag = CFLAG_Max;
		if (NextFlagArg.StartsWith(TEXT("CFLAG_")))
		{
			LexFromString(NextFlag, *NextFlagArg.Mid(6));
		}
		else
		{
			LexFromString(NextFlag, *NextFlagArg);
		}

		if (NextFlag != CFLAG_Max)
		{
			OutCompilerFlags.Add(NextFlag);
		}
		else
		{
			UnknownFlagNameList.Appendf(TEXT("%s%s"), UnknownFlagNameList.Len() > 0 ? TEXT(", ") : TEXT(""), *NextFlagArg);
		}
	}

	if (UnknownFlagNameList.Len() > 0)
	{
		UE_LOGF(LogShaderCompilers, Warning, "Unknown shader compiler flags: %ls", *UnknownFlagNameList);
		return false;
	}

	return true;
}

/** Timer class used to report information on the 'recompileshaders' console command. */
class FRecompileShadersTimer
{
public:
	FRecompileShadersTimer(const TCHAR* InInfoStr=TEXT("Test")) :
		InfoStr(InInfoStr),
		bAlreadyStopped(false)
	{
		StartTime = FPlatformTime::Seconds();
	}

	FRecompileShadersTimer(const FString& InInfoStr) :
		InfoStr(InInfoStr),
		bAlreadyStopped(false)
	{
		StartTime = FPlatformTime::Seconds();
	}

	void Stop(bool DisplayLog = true)
	{
		if (!bAlreadyStopped)
		{
			bAlreadyStopped = true;
			EndTime = FPlatformTime::Seconds();
			TimeElapsed = EndTime-StartTime;
			if (DisplayLog)
			{
				UE_LOGF(LogShaderCompilers, Warning, "		[%ls] took [%.4f] s",*InfoStr,TimeElapsed);
			}
		}
	}

	~FRecompileShadersTimer()
	{
		Stop(true);
	}

protected:
	double StartTime,EndTime;
	double TimeElapsed;
	FString InfoStr;
	bool bAlreadyStopped;
};

namespace
{
	void ListAllShaderTypes()
	{
		UE_LOGF(LogShaderCompilers, Display, "ShaderTypeName, Filename, PermutationCount");
		for (TLinkedList<FShaderType*>::TIterator It(FShaderType::GetTypeList()); It; It.Next())
		{
			UE_LOGF(LogShaderCompilers, Display, "%ls, %ls, %d", (*It)->GetName(), (*It)->GetShaderFilename(), (*It)->GetPermutationCount());
		}

		UE_LOGF(LogShaderCompilers, Display, "VertexFactoryTypeName, Filename");
		for (TLinkedList<FVertexFactoryType*>::TIterator It(FVertexFactoryType::GetTypeList()); It; It.Next())
		{
			UE_LOGF(LogShaderCompilers, Display, "%ls, %ls", (*It)->GetName(), (*It)->GetShaderFilename());
		}
	}

	ODSCRecompileCommand ParseRecompileCommandString(const TCHAR* CmdString, TArray<FString>& OutMaterialsToLoad, FString& OutShaderTypesToLoad, FString& OutRequestedMaterialName, FShaderCompilerFlags& OutExtraCompilerFlags)
	{
		FString CmdName = FParse::Token(CmdString, 0);

		ODSCRecompileCommand CommandType = ODSCRecompileCommand::None;
		OutMaterialsToLoad.Empty();

		if( !CmdName.IsEmpty() && FCString::Stricmp(*CmdName,TEXT("Material"))==0 )
		{
			CommandType = ODSCRecompileCommand::Material;

			// tell other side the material to load, by pathname
			FString RequestedMaterialName( FParse::Token( CmdString, 0 ) );
			OutRequestedMaterialName = RequestedMaterialName;
			UMaterialInterface* MatchingMaterial = nullptr;
			for (TObjectIterator<UMaterialInterface> It; It; ++It)
			{
				UMaterial* Material = It->GetMaterial();

				if (Material && Material->GetName() == RequestedMaterialName)
				{
					OutMaterialsToLoad.Add(It->GetPathName());
					MatchingMaterial = Material;
					break;
				}
			}

			// Find all material instances from the requested material and 
			// request a compile for them.
			if (MatchingMaterial)
			{
				for (TObjectIterator<UMaterialInstance> It; It; ++It)
				{
					if (It && It->IsDependent(MatchingMaterial))
					{
						OutMaterialsToLoad.Add(It->GetPathName());
					}
				}
			}
		}
		else if (!CmdName.IsEmpty() && FCString::Stricmp(*CmdName, TEXT("Global")) == 0)
		{
			CommandType = ODSCRecompileCommand::Global;
		}
		else if (!CmdName.IsEmpty() && FCString::Stricmp(*CmdName, TEXT("Changed")) == 0)
		{
			CommandType = ODSCRecompileCommand::Changed;

			// Compile all the shaders that have changed for the materials we have loaded.
			for (TObjectIterator<UMaterialInterface> It; It; ++It)
			{
				OutMaterialsToLoad.Add(It->GetPathName());
			}
		}
		else if (FCString::Stricmp(*CmdName, TEXT("All")) == 0)
		{
			CommandType = ODSCRecompileCommand::Material;

			// tell other side all the materials to load, by pathname
			for (TObjectIterator<UMaterialInterface> It; It; ++It)
			{
				OutMaterialsToLoad.Add(It->GetPathName());
			}
		}
		else if (FCString::Stricmp(*CmdName, TEXT("listtypes")) == 0)
		{
			ListAllShaderTypes();
		}
		else
		{
			CommandType = ODSCRecompileCommand::SingleShader;

			OutShaderTypesToLoad = CmdName;

			// Parse optional extra compiler flags from commandline
			const FString FlagsStr(FParse::Token(CmdString, false));
			ParseShaderCompilerFlags(*FlagsStr, OutExtraCompilerFlags);

			// tell other side which materials to load and compile the single
			// shader for.
			for (TObjectIterator<UMaterialInterface> It; It; ++It)
			{
				OutMaterialsToLoad.Add(It->GetPathName());
			}
		}

		return CommandType;
	}
}

static int32 GODSCMaterialUpdateFlags = 0;
static FAutoConsoleVariableRef CVarODSCMaterialUpdateFlags(
	TEXT("ODSC.MaterialUpdateFlags"),
	GODSCMaterialUpdateFlags,
	TEXT("Changes the material update flags when ODSC receives new shaders and needs to update the materials\n")
	TEXT("0 (default): no additional work\n")
	TEXT("1: Reregister all components while updating the material\n")
	TEXT("2: Sync with the rendering thread after all the calls to RecacheUniformExpressions\n")
	TEXT("4 (legacy): Recreates only the render state for *all* components, including the ones not changed by ODSC\n")
);

void ProcessCookOnTheFlyShaders(bool bReloadGlobalShaders, const TArray<uint8>& MeshMaterialMaps, const TArray<FString>& MaterialsToLoad, const TArray<uint8>& GlobalShaderMap, EShaderPlatform ShaderPlatform)
{
	TRACE_CPUPROFILER_EVENT_SCOPE(ProcessCookOnTheFlyShaders);
	check(IsInGameThread());

	bool bHasFlushed = false;

	auto DoFlushIfNecessary = [&bHasFlushed]() {
		if (!bHasFlushed )
		{
			// now we need to refresh the RHI resources
			FlushRenderingCommands();
			bHasFlushed = true;
		}
	};

	// reload the global shaders
	if (bReloadGlobalShaders)
	{
		DoFlushIfNecessary();

		// Some platforms rely on global shaders to be created to implement basic RHI functionality
		TGuardValue<int32> Guard(GCreateShadersOnLoad, 1);
		CompileGlobalShaderMap(true);
	}

	// load all the mesh material shaders if any were sent back
	if (MeshMaterialMaps.Num() > 0)
	{
		DoFlushIfNecessary();

		// parse the shaders
		FMemoryReader MemoryReader(MeshMaterialMaps, true);
		FNameAsStringProxyArchive Ar(MemoryReader);

		TArray<UMaterialInterface*> LoadedMaterials;
		// The renderer may have switched since this request was sent.
		FMaterialShaderMap::LoadForRemoteRecompile(Ar, ShaderPlatform, LoadedMaterials);

		// Only update materials if we need to.
		if (LoadedMaterials.Num())
		{
			// need to force material update flag when reloading default material 
			// since it may be used by any primitive in depth/shadow passes
			const bool bIsDefaultMaterial = LoadedMaterials.ContainsByPredicate([](UMaterialInterface* MaterialInterface)
			{
				UMaterial* Material = Cast<UMaterial>(MaterialInterface);
				return Material != nullptr && Material->IsDefaultMaterial();
			});
			const uint32 MaterialUpdateFlags = GODSCMaterialUpdateFlags | (bIsDefaultMaterial ? 1 : 0);

			// this will stop the rendering thread, and reattach components, in the destructor
			FMaterialUpdateContext UpdateContext(MaterialUpdateFlags);

			// gather the shader maps to reattach
			for (UMaterialInterface* Material : LoadedMaterials)
			{
				// ~FMaterialUpdateContext takes care of calling RecacheUniformExpressions on all MaterialInstances, no need to call it twice
				if (Cast<UMaterialInstance>(Material) == nullptr)
				{
					Material->RecacheUniformExpressions(true);
				}

				UpdateContext.AddMaterialInterface(Material);
			}
		}
	}

	// load all the global shaders if any were sent back
	if (GlobalShaderMap.Num() > 0)
	{
		DoFlushIfNecessary();

		// parse the shaders
		FMemoryReader MemoryReader(GlobalShaderMap, true);
		FNameAsStringProxyArchive Ar(MemoryReader);

		LoadGlobalShadersForRemoteRecompile(Ar, ShaderPlatform);
	}
}

/**
* Forces a recompile of the global shaders.
*/
void RecompileGlobalShaders()
{
#if WITH_EDITOR
	if (!FPlatformProperties::RequiresCookedData())
	{
		UMaterialInterface::IterateOverActiveFeatureLevels([](ERHIFeatureLevel::Type InFeatureLevel) 
		{
			auto ShaderPlatform = GShaderPlatformForFeatureLevel[InFeatureLevel];

			// Flush pending accesses to the existing global shaders. This must happen before every Empty(), not just once:
			// VerifyGlobalShaders can finish synchronously and enqueue render commands that read any
			// platform's global shader map
			FlushRenderingCommands();

			GetGlobalShaderMap(ShaderPlatform)->Empty();
			VerifyGlobalShaders(ShaderPlatform, nullptr, false);
		});

		GShaderCompilingManager->ProcessAsyncResults(false, true);
	}
#endif // WITH_EDITOR
}

#if WITH_EDITOR
void ReloadGlobalShaders();

static void OnRayTracingSimplifiedMaterialOverrideChanged()
{
	if (!GIsEditor || IsRunningCommandlet() || !FApp::CanEverRender() || !GIsRHIInitialized || !ApplyRayTracingSimplifiedMaterialOverride())
	{
		return;
	}

	const bool bSimplifiedMaterial = IsRayTracingSimplifiedMaterialPlatform(GMaxRHIShaderPlatform);
	UE_LOGF(LogShaderCompilers, Display, "Ray tracing mode switched to %ls, recompiling global and material shaders.", bSimplifiedMaterial ? TEXT("SimplifiedMaterial") : TEXT("Full"));

	FGlobalComponentRecreateRenderStateContext RecreateRenderState;

	RetireMaterialShaderMapLayouts();

	ReloadGlobalShaders();
	FinishRecompileGlobalShaders();

	const bool bCacheAllRemainingShaders = false;
	UMaterial::AllMaterialsCacheResourceShadersForRendering(true, bCacheAllRemainingShaders);
	UMaterialInstance::AllMaterialsCacheResourceShadersForRendering(true, bCacheAllRemainingShaders);
}

static FAutoConsoleVariableSink CVarRayTracingSimplifiedMaterialOverrideSink(FConsoleCommandDelegate::CreateStatic(&OnRayTracingSimplifiedMaterialOverrideChanged));
#endif // WITH_EDITOR

void GetOutdatedShaderTypes(TArray<const FShaderType*>& OutdatedShaderTypes, TArray<const FShaderPipelineType*>& OutdatedShaderPipelineTypes, TArray<const FVertexFactoryType*>& OutdatedFactoryTypes)
{
#if WITH_EDITOR
	for (int PlatformIndex = 0; PlatformIndex < SP_NumPlatforms; ++PlatformIndex)
	{
		const FGlobalShaderMap* ShaderMap = GGlobalShaderMap[PlatformIndex];
		if (ShaderMap)
		{
			ShaderMap->GetOutdatedTypes(OutdatedShaderTypes, OutdatedShaderPipelineTypes, OutdatedFactoryTypes);
		}
	}

	FMaterialShaderMap::GetAllOutdatedTypes(OutdatedShaderTypes, OutdatedShaderPipelineTypes, OutdatedFactoryTypes);

	for (int32 TypeIndex = 0; TypeIndex < OutdatedShaderTypes.Num(); TypeIndex++)
	{
		UE_LOGF(LogShaders, Warning, "		Recompiling %ls", OutdatedShaderTypes[TypeIndex]->GetName());
	}
	for (int32 TypeIndex = 0; TypeIndex < OutdatedShaderPipelineTypes.Num(); TypeIndex++)
	{
		UE_LOGF(LogShaders, Warning, "		Recompiling %ls", OutdatedShaderPipelineTypes[TypeIndex]->GetName());
	}
	for (int32 TypeIndex = 0; TypeIndex < OutdatedFactoryTypes.Num(); TypeIndex++)
	{
		UE_LOGF(LogShaders, Warning, "		Recompiling %ls", OutdatedFactoryTypes[TypeIndex]->GetName());
	}
#endif // WITH_EDITOR
}

bool RecompileShaders(const TCHAR* Cmd, FOutputDevice& Ar)
{
	// if this platform can't compile shaders, then we try to send a message to a file/cooker server
	if (FPlatformProperties::RequiresCookedData())
	{
#if WITH_ODSC
		TArray<FString> MaterialsToLoad;
		FString ShaderTypesToLoad;
		FString RequestedMaterialName;
		FShaderCompilerFlags ExtraCompilerFlags;
		ODSCRecompileCommand CommandType = ParseRecompileCommandString(Cmd, MaterialsToLoad, ShaderTypesToLoad, RequestedMaterialName, ExtraCompilerFlags);

		const EShaderPlatform TargetShaderPlatform = GetRuntimeSwitchedShaderPlatform();
		ERHIFeatureLevel::Type TargetFeatureLevel = GetMaxSupportedFeatureLevel(TargetShaderPlatform);
		const EMaterialQualityLevel::Type ActiveQualityLevel = GetCachedScalabilityCVars().MaterialQualityLevel;
		if (FODSCManager::IsODSCActive())
		{
			GODSCManager->AddThreadedRequest(MaterialsToLoad, ShaderTypesToLoad, TargetShaderPlatform, TargetFeatureLevel, ActiveQualityLevel, CommandType, RequestedMaterialName, ExtraCompilerFlags);
		}
		else
		{
			UE_LOGF(LogShaders, Error, "Tried to use recompileshaders but ODSC is not active");
		}
#endif
		return true;
	}

#if WITH_EDITOR
	FString FlagStr(FParse::Token(Cmd, 0));
	if (FlagStr.Len() > 0)
	{
		TRACE_CPUPROFILER_EVENT_SCOPE(RecompileShaders);
		GWarn->BeginSlowTask( NSLOCTEXT("ShaderCompilingManager", "BeginRecompilingShadersTask", "Recompiling shaders"), true );

		// Flush the shader file cache so that any changes to shader source files will be detected
		FlushShaderFileCache();
		FlushRenderingCommands();

		if (FCString::Stricmp(*FlagStr,TEXT("Changed")) == 0)
		{
			TArray<const FShaderType*> OutdatedShaderTypes;
			TArray<const FVertexFactoryType*> OutdatedFactoryTypes;
			TArray<const FShaderPipelineType*> OutdatedShaderPipelineTypes;
			{
				FRecompileShadersTimer SearchTimer(TEXT("Searching for changed files"));
				GetOutdatedShaderTypes(OutdatedShaderTypes, OutdatedShaderPipelineTypes, OutdatedFactoryTypes);
			}

			if (OutdatedShaderPipelineTypes.Num() > 0 || OutdatedShaderTypes.Num() > 0 || OutdatedFactoryTypes.Num() > 0)
			{
				FRecompileShadersTimer TestTimer(TEXT("RecompileShaders Changed"));

				UpdateReferencedUniformBufferNames(OutdatedShaderTypes, OutdatedFactoryTypes, OutdatedShaderPipelineTypes);

				// Kick off global shader recompiles
				UMaterialInterface::IterateOverActiveFeatureLevels([&](ERHIFeatureLevel::Type InFeatureLevel) {
					auto ShaderPlatform = GShaderPlatformForFeatureLevel[InFeatureLevel];
					BeginRecompileGlobalShaders(OutdatedShaderTypes, OutdatedShaderPipelineTypes, ShaderPlatform);
					// Block on global shader compilation. Do this for each feature level/platform compiled as otherwise global shader compile job IDs collide.
					FinishRecompileGlobalShaders();
				});

				// Kick off material shader recompiles
				UMaterialInterface::IterateOverActiveFeatureLevels([&](ERHIFeatureLevel::Type InFeatureLevel) {
					auto ShaderPlatform = GShaderPlatformForFeatureLevel[InFeatureLevel];
					UE::MaterialBuild::UpdateMaterialShaders(OutdatedShaderTypes, OutdatedShaderPipelineTypes, OutdatedFactoryTypes, ShaderPlatform);
				});

				GWarn->StatusUpdate(0, 1, NSLOCTEXT("ShaderCompilingManager", "CompilingGlobalShaderStatus", "Compiling global shaders..."));
			}
			else
			{
				UE_LOGF(LogShaderCompilers, Warning, "No Shader changes found.");
			}
		}
		else if (FCString::Stricmp(*FlagStr, TEXT("Global")) == 0)
		{
			FRecompileShadersTimer TestTimer(TEXT("RecompileShaders Global"));
			RecompileGlobalShaders();
		}
		else if (FCString::Stricmp(*FlagStr, TEXT("Material")) == 0)
		{
			FString RequestedMaterialName(FParse::Token(Cmd, 0));
			FRecompileShadersTimer TestTimer(FString::Printf(TEXT("Recompile Material %s"), *RequestedMaterialName));

			ITargetPlatformManagerModule& TPM = GetTargetPlatformManagerRef();
			FString TargetPlatformName(FParse::Token(Cmd, 0));
			const ITargetPlatform* TargetPlatform = nullptr;
			if (TargetPlatformName.Len() > 0)
			{
				TargetPlatform = TPM.FindTargetPlatform(TargetPlatformName);
			}

			bool bMaterialFound = false;
			for( TObjectIterator<UMaterialInterface> It; It; ++It )
			{
				UMaterialInterface* Material = *It;
				if( Material && Material->GetName() == RequestedMaterialName)
				{
					bMaterialFound = true;

					// <Pre/Post>EditChange will force a re-creation of the resource,
					// in turn recompiling the shader.
					if (TargetPlatform)
					{
						Material->BeginCacheForCookedPlatformData(TargetPlatform);
						while (!Material->IsCachedCookedPlatformDataLoaded(TargetPlatform))
						{
							FPlatformProcess::Sleep(0.1f);
							GShaderCompilingManager->ProcessAsyncResults(false, false);
						}
						Material->ClearCachedCookedPlatformData(TargetPlatform);
					}
					else
					{
						Material->PreEditChange(nullptr);
						Material->PostEditChange();
					}

					break;
				}
			}

			if (!bMaterialFound)
			{
				TestTimer.Stop(false);
				UE_LOGF(LogShaderCompilers, Warning, "Couldn't find Material %ls!", *RequestedMaterialName);
			}
		}
		else if (FCString::Stricmp(*FlagStr, TEXT("All")) == 0)
		{
			FRecompileShadersTimer TestTimer(TEXT("RecompileShaders"));
			RecompileGlobalShaders();

			FMaterialUpdateContext UpdateContext(0);
			for( TObjectIterator<UMaterial> It; It; ++It )
			{
				UMaterial* Material = *It;
				if( Material )
				{
					UE_LOGF(LogShaderCompilers, Log, "recompiling [%ls]",*Material->GetFullName());
					UpdateContext.AddMaterial(Material);

					// <Pre/Post>EditChange will force a re-creation of the resource,
					// in turn recompiling the shader.
					Material->PreEditChange(nullptr);
					Material->PostEditChange();
				}
			}
		}
		else if (FCString::Stricmp(*FlagStr, TEXT("listtypes")) == 0)
		{
			ListAllShaderTypes();
		}
		else
		{
			constexpr bool bSearchAsRegexFilter = true;
			TArray<const FShaderType*> ShaderTypes = FShaderType::GetShaderTypesByFilename(*FlagStr, bSearchAsRegexFilter);
			TArray<const FShaderPipelineType*> ShaderPipelineTypes = FShaderPipelineType::GetShaderPipelineTypesByFilename(*FlagStr, bSearchAsRegexFilter);

			if (ShaderTypes.Num() > 0 || ShaderPipelineTypes.Num() > 0)
			{
				FRecompileShadersTimer TestTimer(TEXT("RecompileShaders SingleShader"));
				
				UpdateReferencedUniformBufferNames(ShaderTypes, {}, ShaderPipelineTypes);

				// Parse optional extra compiler flags from commandline
				FShaderCompilerFlags ExtraCompilerFlags;
				const FString FlagsStr(FParse::Token(Cmd, false));
				ParseShaderCompilerFlags(*FlagsStr, ExtraCompilerFlags);

				UMaterialInterface::IterateOverActiveFeatureLevels([&](ERHIFeatureLevel::Type InFeatureLevel) {
					auto ShaderPlatform = GShaderPlatformForFeatureLevel[InFeatureLevel];
					BeginRecompileGlobalShaders(ShaderTypes, ShaderPipelineTypes, ShaderPlatform, nullptr, ExtraCompilerFlags);
					FinishRecompileGlobalShaders();
				});
			}
		}

		GWarn->EndSlowTask();

		return true;
	}

	UE_LOGF(LogShaderCompilers, Warning, "Invalid parameter. \n"
											 "Options are: \n"
											 "    'Changed'             Recompile just the shaders that have source file changes.\n"
											 "    'Global'              Recompile just the global shaders.\n"
											 "    'Material [name]'     Recompile all the shaders for a single material.\n"
											 "    'Listtypes'           List all the shader type and vertex factory type class names and their source file path.  Can be used to find shader file names to be used with `recompileshaders [shaderfilename]`.\n"
											 "    'All'                 Recompile all materials.\n"
											 "    [filename] [flags]    Compile all shaders associated with a specific filename or regular expression (including '*' for any characters). Optionally add CFLAG entries concatenated with '+'.\n");
#endif // WITH_EDITOR

	return true;
}

// Declare dummy global PSO collector which doesn't do anything during collection but list to compile is setup below
// in optimized tasks so shaders can be created in parallel to offload the game thread during startup (5+ shaders)
static const TCHAR* GlobalComputePSOCollectorName = TEXT("GlobalComputePSOCollector");
FRegisterGlobalPSOCollectorFunction RegisterGlobalComputePSOCollector(nullptr, GlobalComputePSOCollectorName);

void PrecacheComputePipelineStatesForGlobalShaders(ERHIFeatureLevel::Type FeatureLevel, const ITargetPlatform* TargetPlatform)
{
	const FPSOPrecacheSettings& PSOPrecacheSettings = UPSOPrecacheSettingsManager::GetSettings();
	if (PSOPrecacheSettings.GlobalShaderMode == 0)
	{
		return;
	}


	bool bIsPSOShaderPreloadingEnabled = IsPSOShaderPreloadingEnabled();
	bool bIsPSOPrecachingEnabled = GetPSOPrecacheMode() == EPSOPrecacheMode::PSO && PipelineStateCache::IsPSOPrecachingEnabled();
	
	if (!bIsPSOShaderPreloadingEnabled && !bIsPSOPrecachingEnabled)
	{
		return;
	}

	TRACE_CPUPROFILER_EVENT_SCOPE(PrecacheComputePipelineStatesForGlobalShaders);

	FPlatformTypeLayoutParameters LayoutParams;
	LayoutParams.InitializeForPlatform(TargetPlatform);
	EShaderPermutationFlags PermutationFlags = GetShaderPermutationFlags(LayoutParams);

	EShaderPlatform ShaderPlatform = GetFeatureLevelShaderPlatform(FeatureLevel);
	FGlobalShaderMap* GlobalShaderMap = GetGlobalShaderMap(ShaderPlatform);
	
	bool bAlwaysPreloadShaders = (PSOPrecacheSettings.GlobalShaderMode == 2) && bIsPSOShaderPreloadingEnabled;

	// some RHIs (OpenGL) can only create shaders on the Render thread. Queue the creation instead of doing it here.
	TArray<TShaderRef<FShader>> ComputeShadersToPrecache;
	for (TLinkedList<FShaderType*>::TIterator ShaderTypeIt(FShaderType::GetTypeList()); ShaderTypeIt; ShaderTypeIt.Next())
	{
		FGlobalShaderType* GlobalShaderType = ShaderTypeIt->GetGlobalShaderType();
		if (!GlobalShaderType || (!bAlwaysPreloadShaders && GlobalShaderType->GetFrequency() != SF_Compute))
		{
			continue;
		}

		int32 ShaderPermutationPerGlobalShaderType = 0;
		for (int32 PermutationId = 0; PermutationId < GlobalShaderType->GetPermutationCount(); PermutationId++)
		{
			if (GlobalShaderType->ShouldCompilePermutation(ShaderPlatform, PermutationId, PermutationFlags))
			{
				// ShouldPrecachePermutation is here to drive *PSO* precaching, but we should still preload the shaders anyway
				if (bAlwaysPreloadShaders || GlobalShaderType->ShouldPrecachePermutation(ShaderPlatform, PermutationId, PermutationFlags) == EShaderPermutationPrecacheRequest::Precached)
				{
					TShaderRef<FShader> GlobalShader = GlobalShaderMap->GetShader(GlobalShaderType, PermutationId);
					if (GlobalShader.IsValid())
					{
						ComputeShadersToPrecache.Add(GlobalShader);
						ShaderPermutationPerGlobalShaderType++;
					}
				}

			}
		}

		/*
		int32 PermutationCountLimit = 300;
		ensureMsgf(
			ShaderPermutationPerGlobalShaderType < PermutationCountLimit,
			TEXT("Global shader %s has %i permutations to precache: probably more than it needs."),
			GlobalShaderType->GetName(), ShaderPermutationPerGlobalShaderType);
		*/
	}
	
	if (ComputeShadersToPrecache.Num() > 0)
	{
		if (bIsPSOPrecachingEnabled)
		{
			UE_LOGF(LogShaders, Display, "Precaching %d global compute shaders", ComputeShadersToPrecache.Num());

			struct FGlobalComputePSOPrecacheData
			{
				FGlobalComputePSOPrecacheData(int Count)
				{
					PSOInitializers.Reserve(Count);
				}

				FPSOPrecacheDataArray PSOInitializers;
				FCriticalSection PSOInitializersCS;
			};
			FGlobalComputePSOPrecacheData* GlobalComputePSOPrecacheData = new FGlobalComputePSOPrecacheData(ComputeShadersToPrecache.Num());			

			auto PrecacheComputePipelineState = [GlobalComputePSOPrecacheData, PSOPrecacheSettings](TShaderRef<FShader>& GlobalShader)
			{
				// PSO precache shaders are not required to all load correctly
				constexpr bool bRequired = false;
				FRHIComputeShader* RHIComputeShader = static_cast<FRHIComputeShader*>(GlobalShader.GetRHIShaderBase(SF_Compute, bRequired));
				if (RHIComputeShader)
				{							
					static const int32 GlobalComputePSOCollectorIndex = FGlobalPSOCollectorManager::GetIndex(GlobalComputePSOCollectorName);

					check(!RHIComputeShader->HasSpecializationConstants() || !GlobalShader.GetSpecializationConstants().IsEmpty());
					FComputePipelineStateInitializer ComputeInitializer(RHIComputeShader, GlobalShader.GetSpecializationConstants());
								
					FPSOPrecacheData PSOPrecacheData;
					PSOPrecacheData.Type = FPSOPrecacheData::EType::Compute;
					PSOPrecacheData.ComputeInitializer = ComputeInitializer;
					PSOPrecacheData.InMemoryMode = (PSOPrecacheSettings.bKeepGlobalComputePSOsInMemory && KeepPrecachedPSOsInMemoryForActiveMaterials()) ? EPSOPrecacheInMemoryMode::Cached : EPSOPrecacheInMemoryMode::Uncached;
					#if PSO_PRECACHING_VALIDATE
					PSOPrecacheData.ResourceName = GlobalShader.GetType()->GetName();
					PSOPrecacheData.PSOCollectorIndex = GlobalComputePSOCollectorIndex;
					PSOPrecacheData.VertexFactoryType = nullptr;
					#endif // PSO_PRECACHING_VALIDATE

					FScopeLock ScopeLock(&GlobalComputePSOPrecacheData->PSOInitializersCS);
					GlobalComputePSOPrecacheData->PSOInitializers.Add(MoveTemp(PSOPrecacheData));
				}
			};

			if (GRHIGlobals.SupportsMultithreadedShaderCreation)
			{
				TArray<UE::Tasks::TTask<void>> Tasks;
				for (TShaderRef<FShader>& GlobalShader : ComputeShadersToPrecache)
				{
					Tasks.Emplace(UE::Tasks::Launch(TEXT("PrecachePSOsForGlobalShaders"),
						[&GlobalShader, PrecacheComputePipelineState]()
						{
							PrecacheComputePipelineState(GlobalShader);
						}
					));
				}
				ENQUEUE_RENDER_COMMAND(WaitOnPSOPrecacheTasks)(
					[ComputeShadersToPrecache = MoveTemp(ComputeShadersToPrecache), Tasks = MoveTemp(Tasks), GlobalComputePSOPrecacheData](FRHICommandListImmediate& RHICmdList)
					{
						UE::Tasks::Wait(Tasks);

						RequestPrecachePSOs(EPSOPrecacheType::Global, GlobalComputePSOPrecacheData->PSOInitializers);
						delete GlobalComputePSOPrecacheData;
					});
			}
			else
			{
				ENQUEUE_RENDER_COMMAND(PrecachePSOsForGlobalShaders)(
					[ComputeShadersToPrecache = MoveTemp(ComputeShadersToPrecache), GlobalComputePSOPrecacheData, PrecacheComputePipelineState](FRHICommandListImmediate& RHICmdList)
					{
						for (TShaderRef<FShader> GlobalShader : ComputeShadersToPrecache)
						{
							PrecacheComputePipelineState(GlobalShader);
						}
						
						RequestPrecachePSOs(EPSOPrecacheType::Global, GlobalComputePSOPrecacheData->PSOInitializers);
						delete GlobalComputePSOPrecacheData;
					});
			}
		}
		else if (IsPSOShaderPreloadingEnabled())
		{
			// Kick off preloading tasks.
			FGraphEventArray Events;
			for (TShaderRef<FShader> GlobalShader : ComputeShadersToPrecache)
			{
				GlobalShader.GetResource()->PreloadShader(GlobalShader->GetResourceIndex(), Events);
			}
		}
	}
		
	// Collect all global graphics PSOs
	FSceneTexturesConfigInitSettings SceneTexturesConfigInitSettings;
	SceneTexturesConfigInitSettings.FeatureLevel = FeatureLevel;

	FSceneTexturesConfig SceneTexturesConfig;
	SceneTexturesConfig.Init(SceneTexturesConfigInitSettings);
	
	FPSOPrecacheDataArray GlobalPSOInitializers;
	GlobalPSOInitializers.Reserve(1024);
	
	for (int32 Index = 0; Index < FGlobalPSOCollectorManager::GetPSOCollectorCount(); ++Index)
	{
		GlobalPSOCollectorFunction CollectFunction = FGlobalPSOCollectorManager::GetCollectFunction(Index);
		if (CollectFunction)
		{
			CollectFunction(SceneTexturesConfig, Index, GlobalPSOInitializers);
		}
	}

	// Set if the global graphics PSOs need to be kept in memory or not
	for (FPSOPrecacheData& PrecacheData : GlobalPSOInitializers)
	{
		PrecacheData.InMemoryMode = (PSOPrecacheSettings.bKeepGlobalGraphicPSOsInMemory && KeepPrecachedPSOsInMemoryForActiveMaterials()) ? EPSOPrecacheInMemoryMode::Cached : EPSOPrecacheInMemoryMode::Uncached;
	}

	RequestPrecachePSOs(EPSOPrecacheType::Global, GlobalPSOInitializers);
}

void ReloadGlobalShaders()
{
	UE_LOGF(LogShaders, Display, "Reloading global shaders...");

	// Flush pending accesses to the existing global shaders.
	FlushRenderingCommands();

	UMaterialInterface::IterateOverActiveFeatureLevels(
		[&](ERHIFeatureLevel::Type InFeatureLevel)
		{
			auto ShaderPlatform = GShaderPlatformForFeatureLevel[InFeatureLevel];
			GetGlobalShaderMap(ShaderPlatform)->ReleaseAllSections();
			CompileGlobalShaderMap(InFeatureLevel, true);
			VerifyGlobalShaders(ShaderPlatform, nullptr, false);
		}
	);

	// Invalidate global bound shader states so they will be created with the new shaders the next time they are set (in SetGlobalBoundShaderState)
	for (TLinkedList<FGlobalBoundShaderStateResource*>::TIterator It(FGlobalBoundShaderStateResource::GetGlobalBoundShaderStateList()); It; It.Next())
	{
		BeginUpdateResourceRHI(*It);
	}

	PropagateGlobalShadersToAllPrimitives();
}

static FAutoConsoleCommand CCmdReloadGlobalShaders = FAutoConsoleCommand(
	TEXT("ReloadGlobalShaders"),
	TEXT("Reloads the global shaders file"),
	FConsoleCommandDelegate::CreateStatic(ReloadGlobalShaders)
);

bool RecompileChangedShadersForPlatform(const FString& PlatformName)
{
	// figure out what shader platforms to recompile
	ITargetPlatformManagerModule* TPM = GetTargetPlatformManager();
	ITargetPlatform* TargetPlatform = TPM->FindTargetPlatform(PlatformName);
	if (TargetPlatform == nullptr)
	{
		UE_LOGF(LogShaders, Display, "Failed to find target platform module for %ls", *PlatformName);
		return false;
	}

	TArray<FName> DesiredShaderFormats;
	TargetPlatform->GetAllTargetedShaderFormats(DesiredShaderFormats);

	// figure out which shaders are out of date
	TArray<const FShaderType*> OutdatedShaderTypes;
	TArray<const FVertexFactoryType*> OutdatedFactoryTypes;
	TArray<const FShaderPipelineType*> OutdatedShaderPipelineTypes;

	// Pick up new changes to shader files
	FlushShaderFileCache();

	GetOutdatedShaderTypes(OutdatedShaderTypes, OutdatedShaderPipelineTypes, OutdatedFactoryTypes);
	UE_LOGF(LogShaders, Display, "We found %d out of date shader types, %d outdated pipeline types, and %d out of date VF types!", OutdatedShaderTypes.Num(), OutdatedShaderPipelineTypes.Num(), OutdatedFactoryTypes.Num());

#if WITH_EDITOR
	UpdateReferencedUniformBufferNames(OutdatedShaderTypes, OutdatedFactoryTypes, OutdatedShaderPipelineTypes);
#endif

	for (int32 FormatIndex = 0; FormatIndex < DesiredShaderFormats.Num(); FormatIndex++)
	{
		// get the shader platform enum
		const EShaderPlatform ShaderPlatform = ShaderFormatToLegacyShaderPlatform(DesiredShaderFormats[FormatIndex]);

		// Only compile for the desired platform if requested
		// Kick off global shader recompiles
		BeginRecompileGlobalShaders(OutdatedShaderTypes, OutdatedShaderPipelineTypes, ShaderPlatform);

		// Block on global shaders
		FinishRecompileGlobalShaders();
#if WITH_EDITOR
		// we only want to actually compile mesh shaders if we have out of date ones
		if (OutdatedShaderTypes.Num() || OutdatedFactoryTypes.Num())
		{
			for (TObjectIterator<UMaterialInterface> It; It; ++It)
			{
				(*It)->ClearCachedCookedPlatformData(TargetPlatform);
			}
		}
#endif // WITH_EDITOR
	}

	if (OutdatedFactoryTypes.Num() || OutdatedShaderTypes.Num())
	{
		return true;
	}
	return false;
}

extern ENGINE_API const TCHAR* ODSCCmdEnumToString(ODSCRecompileCommand Cmd)
{
	switch (Cmd)
	{
	case ODSCRecompileCommand::None:
		return TEXT("None");
	case ODSCRecompileCommand::Changed:
		return TEXT("Change");
	case ODSCRecompileCommand::Global:
		return TEXT("Global");
	case ODSCRecompileCommand::Material:
		return TEXT("Material");
	case ODSCRecompileCommand::SingleShader:
		return TEXT("SingleShader");
	case ODSCRecompileCommand::ResetMaterialCache:
			return TEXT("ResetMaterialCache");
	}
	ensure(false);
	return TEXT("Unknown");
}

void LoadGlobalShadersForRemoteRecompile(FArchive& Ar, EShaderPlatform ShaderPlatform)
{
	uint8 bIsValid = 0;
	Ar << bIsValid;

	if (bIsValid)
	{
		FlushRenderingCommands();

		FGlobalShaderMap* NewGlobalShaderMap = new FGlobalShaderMap(ShaderPlatform);
		if (NewGlobalShaderMap)
		{
			NewGlobalShaderMap->LoadFromGlobalArchive(Ar);

			FString FailureReason;
			bool bIsNewGlobalShaderMapComplete = IsGlobalShaderMapComplete(nullptr, NewGlobalShaderMap, ShaderPlatform, &FailureReason);

			if (bIsNewGlobalShaderMapComplete)
			{
				if (GGlobalShaderMap[ShaderPlatform])
				{
					GGlobalShaderMap[ShaderPlatform]->ReleaseAllSections();
					delete GGlobalShaderMap[ShaderPlatform];
					GGlobalShaderMap[ShaderPlatform] = nullptr;
				}
				GGlobalShaderMap[ShaderPlatform] = NewGlobalShaderMap;

				VerifyGlobalShaders(ShaderPlatform, nullptr, false);

				// Invalidate global bound shader states so they will be created with the new shaders the next time they are set (in SetGlobalBoundShaderState)
				for (TLinkedList<FGlobalBoundShaderStateResource*>::TIterator It(FGlobalBoundShaderStateResource::GetGlobalBoundShaderStateList()); It; It.Next())
				{
					BeginUpdateResourceRHI(*It);
				}

				PropagateGlobalShadersToAllPrimitives();
			}
			else
			{
				FString ErrorMessage = FString::Printf(TEXT("New global shader map is incomplete and will not be used. Reason:\n%s\n"
													        "Please check the ODSC server log & that client/editor are compiled"), *FailureReason);

				UE_LOGF(LogShaderCompilers, Error, "%ls", *ErrorMessage);
#if WITH_ODSC
				FODSCManager::ReportODSCError(ErrorMessage);
#endif
				
				delete NewGlobalShaderMap;
			}
		}
	}
}

#if WITH_EDITOR
namespace UE::LateShaderRegistration::Private
{
	// Game thread only.
	static int32 NumGlobalShaderSubmissions = 0;

	// RefetchFiles already have a section, but one that predates a late type added to the same file.
	static void FetchGlobalShaderSectionsFromDDC(EShaderPlatform Platform, const TSet<FString>& RefetchFiles, int32& OutHits, int32& OutMisses)
	{
		using namespace UE::DerivedData;

		OutHits = 0;
		OutMisses = 0;
		FGlobalShaderMap* GlobalShaderMap = GGlobalShaderMap[Platform];
		if (!GlobalShaderMap)
		{
			return;
		}

		const ITargetPlatform* TargetPlatform = GGlobalShaderTargetPlatform[Platform];
		FGlobalShaderMapId ShaderMapId(Platform, TargetPlatform);

		TArray<FCacheGetRequest> Requests;
		for (const auto& ShaderFilenameDependencies : ShaderMapId.GetShaderFilenameToDependeciesMap())
		{
			if (GlobalShaderMap->FindSection(ShaderFilenameDependencies.Key) && !RefetchFiles.Contains(ShaderFilenameDependencies.Key))
			{
				continue;
			}
			FCacheGetRequest& Request = Requests.AddDefaulted_GetRef();
			Request.Name = GetGlobalShaderMapName(ShaderMapId, Platform, ShaderFilenameDependencies.Key);
			Request.Key = GetGlobalShaderMapKey(ShaderMapId, Platform, TargetPlatform, ShaderFilenameDependencies.Value);
			Request.Policy = UE::Shaders::Internal::ApplyCachePolicy(ECachePolicy::Default);
			Request.UserData = uint64(Requests.Num() - 1);
		}
		if (Requests.IsEmpty())
		{
			return;
		}
		// As CompileGlobalShaderMap: these simulate a cold DDC.
		static const bool bNoShaderDDC = FParse::Param(FCommandLine::Get(), TEXT("noshaderddc")) || FParse::Param(FCommandLine::Get(), TEXT("noglobalshaderddc"));
		if (bNoShaderDDC)
		{
			OutMisses = Requests.Num();
			return;
		}

		const FName ShaderFormat = LegacyShaderPlatformToShaderFormat(Platform);
		TArray<FShaderCacheLoadContext> Loads;
		Loads.Reserve(Requests.Num());
		for (int32 Index = 0; Index < Requests.Num(); ++Index)
		{
			Loads.Emplace(ShaderFormat);
		}
		{
			const EPriority Priority = EPriority::Blocking;
			FRequestOwner BlockingOwner(Priority);
			GetCache().Get(Requests, BlockingOwner, [&Loads, Priority](FCacheGetResponse&& Response)
			{
				if (Response.Status == EStatus::Ok)
				{
					Loads[int32(Response.UserData)].ReadFromRecord(Response.Record, Priority);
				}
			});
			BlockingOwner.Wait();
		}

		TArray<UE::Tasks::FTask> SymbolFetches;
		for (FShaderCacheLoadContext& Load : Loads)
		{
			Load.AppendSymbolFetchTasks(SymbolFetches);
		}
		if (!SymbolFetches.IsEmpty())
		{
			UE::Tasks::Wait(SymbolFetches);
			for (FShaderCacheLoadContext& Load : Loads)
			{
				if (!Load.AreAllSymbolFetchesValid())
				{
					Load.ShaderObjectData.Reset();
				}
			}
		}

		for (FShaderCacheLoadContext& Load : Loads)
		{
			if (Load.ShaderObjectData)
			{
				GlobalShaderMap->AddSection(FGlobalShaderMapSection::CreateFromCache(Load));
				++OutHits;
			}
			else
			{
				++OutMisses;
			}
		}
	}

	// Global shaders have no fallback, so this waits until they exist. LoadingModuleName is loaded but not started yet.
	static void ProcessLateShaderModules(FName LoadingModuleName = NAME_None)
	{
		TArray<FShaderType*> NewShaderTypes;
		TArray<FVertexFactoryType*> NewFactoryTypes;
		TArray<const FShaderPipelineType*> NewPipelineTypes;
		ProcessLateShaderRegistrations(NewShaderTypes, NewFactoryTypes, NewPipelineTypes, LoadingModuleName);
		if (NewShaderTypes.IsEmpty() && NewFactoryTypes.IsEmpty() && NewPipelineTypes.IsEmpty())
		{
			return;
		}

		bool bAnyGlobal = false;
		bool bAnyMaterial = !NewFactoryTypes.IsEmpty();
		for (FShaderType* Type : NewShaderTypes)
		{
			bAnyGlobal |= Type->GetGlobalShaderType() != nullptr;
			bAnyMaterial |= Type->GetMaterialShaderType() != nullptr || Type->GetMeshMaterialShaderType() != nullptr;
		}
		for (const FShaderPipelineType* Pipeline : NewPipelineTypes)
		{
			bAnyGlobal |= Pipeline->IsGlobalTypePipeline();
			bAnyMaterial |= !Pipeline->IsGlobalTypePipeline();
		}
		// CompileGlobalShaderMap leaves the maps of processes that cannot render empty.
		const bool bCanRender = !FPlatformProperties::IsServerOnly() && (IsRunningCommandlet() || FApp::CanEverRender());
		if (bAnyMaterial)
		{
			RetireMaterialShaderMapLayouts();
			UE_LOGF(LogShaderCompilers, Display, "Late shader registration: %d retired material shader map layouts kept alive", GetNumRetiredMaterialShaderMapLayouts());
			ResetLateShaderMaterialRecompiles();
			if (bCanRender && AllowShaderCompiling() && GShaderCompilingManager)
			{
				RecompileSpecialEngineMaterialsForLateTypes();
			}
		}
		if (bAnyGlobal && bCanRender && AllowShaderCompiling() && GShaderCompilingManager)
		{
			TSet<FString> LateGlobalShaderFiles;
			for (FShaderType* Type : NewShaderTypes)
			{
				if (Type->GetGlobalShaderType())
				{
					LateGlobalShaderFiles.Add(Type->GetShaderFilename());
				}
			}
			// A pipeline is stored in the section of its vertex or mesh stage, which may predate it.
			for (const FShaderPipelineType* Pipeline : NewPipelineTypes)
			{
				if (Pipeline->IsGlobalTypePipeline())
				{
					LateGlobalShaderFiles.Add(Pipeline->GetShader(Pipeline->HasMeshShader() ? SF_Mesh : SF_Vertex)->GetShaderFilename());
				}
			}
			// The rendering thread reads the global shader map without a lock.
			if (GIsThreadedRendering)
			{
				FlushRenderingCommands();
			}
			bool bQueuedJobs = false;
			for (int32 PlatformIndex = 0; PlatformIndex < SP_NumPlatforms; ++PlatformIndex)
			{
				const EShaderPlatform Platform = EShaderPlatform(PlatformIndex);
				if (GGlobalShaderMap[Platform])
				{
					int32 NumHits = 0;
					int32 NumMisses = 0;
					FetchGlobalShaderSectionsFromDDC(Platform, LateGlobalShaderFiles, NumHits, NumMisses);
					const int32 SubmissionsBefore = NumGlobalShaderSubmissions;
					VerifyGlobalShaders(Platform, GGlobalShaderTargetPlatform[Platform], /*bLoadedFromCacheFile*/ false);
					bQueuedJobs |= NumGlobalShaderSubmissions != SubmissionsBefore;
					UE_LOGF(LogShaderCompilers, Display, "Late shader registration: platform %ls, global shader sections from the DDC %d, not in the DDC %d",
						*FDataDrivenShaderPlatformInfo::GetName(Platform).ToString(), NumHits, NumMisses);
				}
			}
			// VerifyGlobalShaders only waits on some RHIs, and the module's code may use its shaders straight away.
			if (bQueuedJobs)
			{
				const double WaitStartSeconds = FPlatformTime::Seconds();
				GShaderCompilingManager->FinishCompilation(TEXT("Global"), { GlobalShaderMapId });
				UE_LOGF(LogShaderCompilers, Display, "Late shader registration: waited %.1f ms for late global shaders%ls%ls",
					(FPlatformTime::Seconds() - WaitStartSeconds) * 1000.0, LoadingModuleName.IsNone() ? TEXT("") : TEXT(", before starting "),
					LoadingModuleName.IsNone() ? TEXT("") : *LoadingModuleName.ToString());
			}
		}
	}
}

void EnableLateShaderRegistration()
{
	using namespace UE::LateShaderRegistration::Private;

	checkf(!GDynamicRHI, TEXT("EnableLateShaderRegistration must be called before RHI initialization."));
	if (!AllowShaderCompiling())
	{
		UE_LOGF(LogShaderCompilers, Warning, "EnableLateShaderRegistration ignored: late shader types need shader compiling, which this process does not allow.");
		return;
	}
	GAllowLateShaderRegistration = true;

	// RHI contexts size their static uniform buffer arrays once, when created.
	FUniformBufferStaticSlotRegistry::Get().ReserveLateSlots(MAX_UNIFORM_BUFFER_STATIC_SLOTS);

	static bool bHooked = false;
	if (!bHooked)
	{
		bHooked = true;
		static FDelegateHandle ProcessLoadedObjectsHandle, ModulesChangedHandle, EndFrameHandle, GlobalShaderCompilationHandle;
		FCoreDelegates::OnEnginePreExit.AddLambda([]
		{
			FModuleManager::Get().OnProcessLoadedObjectsCallback().Remove(ProcessLoadedObjectsHandle);
			FModuleManager::Get().OnModulesChanged().Remove(ModulesChangedHandle);
			FCoreDelegates::OnEndFrame.Remove(EndFrameHandle);
			GetOnGlobalShaderCompilation().Remove(GlobalShaderCompilationHandle);
		});
		// VerifyGlobalShaders broadcasts this only when it submits jobs.
		GlobalShaderCompilationHandle = GetOnGlobalShaderCompilation().AddLambda([]
		{
			++NumGlobalShaderSubmissions;
		});
		// Before StartupModule, so the module's global shaders exist before any of its code runs. Types whose directory it
		// maps in StartupModule are deferred to the load event below.
		ProcessLoadedObjectsHandle = FModuleManager::Get().OnProcessLoadedObjectsCallback().AddLambda([](FName ModuleName, bool /*bCanProcessNewlyLoadedObjects*/)
		{
			if (!ModuleName.IsNone() && IsInGameThread() && FShaderTypeRegistration::AreShaderTypesInitialized() && HasPendingLateShaderRegistrations())
			{
				ProcessLateShaderModules(ModuleName);
			}
		});
		ModulesChangedHandle = FModuleManager::Get().OnModulesChanged().AddLambda([](FName ModuleName, EModuleChangeReason Reason)
		{
			if (Reason == EModuleChangeReason::ModuleLoaded && IsInGameThread() && FShaderTypeRegistration::AreShaderTypesInitialized() && HasPendingLateShaderRegistrations())
			{
				ProcessLateShaderModules();
			}
		});
		EndFrameHandle = FCoreDelegates::OnEndFrame.AddLambda([]
		{
			// Binaries loaded without a module load event on the game thread. Unlike a module load, nothing has stopped the
			// threads that read the type lists the commit adds to.
			if (HasPendingLateShaderRegistrations())
			{
				if (GIsThreadedRendering)
				{
					FlushRenderingCommands();
				}
				FlushAsyncLoading();
				ProcessLateShaderModules();
			}
			ReportStaleDeferredLateShaderTypes(30.0);
			ProcessLateShaderMaterialRecompiles();
		});
	}
}
#endif // WITH_EDITOR

#undef LOCTEXT_NAMESPACE
