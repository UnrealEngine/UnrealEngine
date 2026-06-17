// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Modules/ModuleInterface.h"
#include "Modules/ModuleManager.h"
#include "ISolarisIde.h"
#include "ISolarisModule.h"
#include "SolBuildResults.h"
#include "Async/Future.h"

struct FSolBuildResults;
struct FVerseProjectContainer;

DECLARE_EVENT_OneParam(FSolarisLoadCompilerModule, FOnBuildStarted, const TSharedRef<FSolBuildResults>& /*BuildResults*/);
DECLARE_EVENT_TwoParams(FSolarisLoadCompilerModule, FOnBuildStatistic, const TSharedRef<FSolBuildResults>& /*BuildResults*/, const uLang::SBuildEventInfo& /*EventInfo*/);
DECLARE_EVENT_TwoParams(FSolarisLoadCompilerModule, FOnBuildDiagnostic, const TSharedRef<FSolBuildResults>& /*BuildResults*/, const FSolDiagnostic& /*Diagnostic*/);
DECLARE_EVENT_OneParam(FSolarisLoadCompilerModule, FOnBuildComplete, const TSharedRef<FSolBuildResults>& /*BuildResults*/);
DECLARE_EVENT_TwoParams(FSolarisLoadCompilerModule, FOnBuildAssetDigestComplete, const TSharedRef<FSolBuildResults>& /*BuildResults*/, const TSharedPtr<ISolIdeSourceProject>& /*Project*/);

class ISolarisLoadCompilerModule : public IModuleInterface
{
public:
	static inline ISolarisLoadCompilerModule& Get()
	{
		return FModuleManager::LoadModuleChecked<ISolarisLoadCompilerModule>("SolarisLoadCompiler");
	}
	static inline bool IsLoaded()
	{
		return FModuleManager::Get().IsModuleLoaded("SolarisLoadCompiler");
	}

	/**
	 * Tell the load compiler to switch to a new Verse project with the specified name
	 */
	virtual void SetCurrentProject(const FString& ProjectName) = 0;

	/** 
	 * Delegates for hooking into build phases invoked by this module. 
	 */
	virtual FOnBuildStarted& OnBuildStarted() = 0;
	virtual FOnBuildDiagnostic& OnBuildDiagnostic() = 0;
	virtual FOnBuildStatistic& OnBuildStatistic() = 0;
	virtual FOnBuildDiagnostic& OnBuildAssetsDigestDiagnostic() = 0;
	virtual FOnBuildComplete& OnBuildComplete() = 0;
	virtual FOnBuildStarted& OnBuildAssetDigestStarted() = 0;
	virtual FOnBuildAssetDigestComplete& OnBuildAssetDigestComplete() = 0;

	/** Gets a handle to the Verse source project */
	virtual const TSharedPtr<ISolIdeSourceProject>& GetSourceProject() const = 0;

	enum class ELinkMode : uint8
	{
		Complete,  // Require that compilation succeeds and all link tasks complete successfully
		Start,     // Require that compilation succeeds and no link errors occur, but do not expect all link tasks to complete
		Finish     // Try linking again (without compilation), and require that all link tasks complete successfully at this time
	};

	using EBuildMode = ISolarisModule::EBuildMode;

	struct FBuildParams
	{
		EBuildMode BuildMode = EBuildMode::Incremental;
		ELinkMode LinkMode = ELinkMode::Complete;
	};

	/** Requests that we rebuild all known Verse code in this project. */
	/** NOTE: This methods are not currently async */
	[[nodiscard]] TFuture<TSharedRef<FSolBuildResults>> RequestRebuild() { return RequestRebuild(FBuildParams{}); } // Separate overload so it can be bound to a no-param delegate
	[[nodiscard]] TFuture<TSharedRef<FSolBuildResults>> RequestRebuildWithAdditionalPackages(const FVerseProjectContainer* AdditionalPackages) { return RequestRebuildWithAdditionalPackages(AdditionalPackages, FBuildParams{}); }
	AUTORTFM_OVERRIDE_MAY_DISABLE [[nodiscard]] virtual TFuture<TSharedRef<FSolBuildResults>> RequestRebuild(FBuildParams Params) = 0;
	AUTORTFM_OVERRIDE_MAY_DISABLE [[nodiscard]] virtual TFuture<TSharedRef<FSolBuildResults>> RequestRebuildWithAdditionalPackages(const FVerseProjectContainer* AdditionalPackages, FBuildParams Params) = 0;
	AUTORTFM_OVERRIDE_MAY_DISABLE [[nodiscard]] virtual TFuture<TSharedRef<FSolBuildResults>> RequestRebuildAssetDigest() = 0;

	/** Schedules a Verse build that will execute after the Asset Registry is done with all current queued gathering operations and all module loading phases have completed. */
	virtual void ScheduleBuild(TFunction<void(const TSharedRef<FSolBuildResults>&)> CallbackToExecuteAfterBuild = {}) = 0;

	/** Returns the last compilation results.  Try to avoid using this method and instead utilize the supplied argument in the delegates. */
	virtual TSharedRef<FSolBuildResults> GetLastResults() const = 0;

	/** Retrieves the target runtime for the internal builder -- may be unset, if we haven't triggered a compile yet. */
	virtual TSharedPtr<ISolarisRuntime> GetWorkingRuntime() const = 0;

	/** Gets the currently active editor IDE. */
	virtual TSharedPtr<ISolarisIde> GetEditorIde() const = 0;

	/** Retrieve if the link on load has completed */
	virtual bool HasLinkOnLoadCompleted() const = 0;

	/** Retrieve if the module loading phase has completed */
	virtual bool HasAllModuleLoadingPhaseCompleted() const = 0;

	/** For a given plugin, retrieve all Verse plugins it depends on */
	virtual TArray<FName> GetUsedPluginDependencies(const FName PluginName) const = 0;

	/** For a given plugin, retrieve all UE asset paths it depends on */
	virtual TArray<FName> GetUsedAssetDependencies(const FName PluginName) const = 0;

	/** For a given plugin, retrieve all assets that are requested to be preloaded */
	virtual TSet<FPrimaryAssetId> GetPreloadAssetDependencies(const FName PluginName) const = 0;
	
	/**
	   Disables any building of Verse code for this module until `AllowBuilds()` is called again.
	   By default, builds are enabled. This overrides any direct request to `RequestRebuild()`.
	 */
	virtual void DenyBuilds() = 0;
	
	/** Enables normal building of Verse code for this module. */
	virtual void AllowBuilds() = 0;

	/* Check if building is currently not allowed (i.e. if there have been calls to `DenyBuilds`
	   that have not had the symmetric number of `AllowBuilds` calls made).
	*/
	virtual bool IsBuildingAllowed() const = 0;

	/** For a given project, get the localized strings */
	virtual const uLang::TArray<uLang::FSolLocalizationInfo>* GetLocalizationInfo(const uLang::CUTF8String& Name) = 0;

	/** For a given project, get all strings */
	virtual const uLang::TArray<uLang::FSolLocalizationInfo>* GetStringInfo(const uLang::CUTF8String& Name) = 0;

	/** Notify the module upon discovering a use of an experimental feature. */
	virtual void NotifyUseOfExperimentalFeature() = 0;

	/**
	 * Notify the module upon discovering a use of a @deprecated definition that originates from
	 * outside Verse source - e.g. a serialized reference (placed asset/level) to a @deprecated
	 * Verse class. QualifiedDefinitionName is the fully-qualified Verse name of the definition.
	 */
	virtual void NotifyUseOfDeprecatedFeature(FUtf8String QualifiedDefinitionName) = 0;

	/** Suppress the given set of diagnostics during subsequent builds */
	virtual void SetDiagnosticsToSuppress(TArray<uint16>&& ReferenceCodes) = 0;

	/** Tests to see if a given diagnostic is being suppressed */
	virtual bool IsDiagnosticSuppressed(uint16 ReferenceCode) const = 0;
};
