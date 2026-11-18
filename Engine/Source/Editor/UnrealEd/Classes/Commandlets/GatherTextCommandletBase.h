// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once 

#include "CoreMinimal.h"
#include "UObject/ObjectMacros.h"
#include "Commandlets/Commandlet.h"
#include "GatherTextPathMatcher.h"
#include "LocTextHelper.h"
#include "LocalizationSourceControlUtil.h"
#include "LocalizedAssetUtil.h"
#include "GatherTextCommandletBase.generated.h"

namespace UE::GatherText
{
	class FTextSites;
	struct FTextSite;
}

struct FGatherTextContext
{
	enum class EPreferredPathType : uint8
	{
		/** Generic "root" path, eg) the root folder of a plugin */
		Root,
		/** Content path, eg) the content folder of a plugin */
		Content,
	};

	FTopLevelAssetPath CommandletClass;
	EPreferredPathType PreferredPathType = EPreferredPathType::Root;
};

/**
 * For an incremental gather (-IncrementalGather): what the gather steps of a localization target need to only gather what changed since the
 * target was last gathered, and what they report, which completes the new manifest with the previous one.
 * Each gather step still filters its files as in a full gather, then only gathers again those that changed.
 * @see UGatherTextCommandletBase::SetIncrementalGatherContext
 */
struct FGatherTextIncrementalGatherContext
{
	/** The revision the target was last gathered at, and the revision the workspace is synced to */
	FString GatherRevision;
	FString WorkspaceRevision;

	/** The path of the previous manifest, which completes the text gathered again (it was checked to load before gathering) */
	FString PreviousManifestPath;

	/** The previous Sites, from the localization record file, which tell which previous text to keep (they were loaded before gathering, so it's never null) */
	TSharedPtr<UE::GatherText::FTextSites> PreviousTextSites;

	/**
	 * Reported by the steps: the long package names and the absolute, normalized paths of the files that they filtered in (as in a full gather),
	 * and of those they gathered again. The previous text of the Sites filtered in that weren't gathered again is kept.
	 * The paths are normalized for comparing with the previous Sites (see UE::GatherText::ResolveSiteFilePath); they're not saved, as the steps
	 * gather from their own paths.
	 * Note: The steps that gather incrementally don't parallelize, so they report from the game-thread.
	 */
	TSet<FString> FilteredPackages;
	TSet<FString> GatheredPackages;
	TSet<FString> FilteredFiles;
	TSet<FString> GatheredFiles;
};

struct FGatherTextDelegates
{
	/** Delegate called during a localization gather to allow code to inject new gather and exclude paths for the given localization target */
	// TODO: Deprecate in favor of GetAdditionalGatherPathsForContext
	using FGetAdditionalGatherPaths = TMulticastDelegate<void(const FString& InLocalizationTargetName, TArray<FString>& InOutIncludePathFilters, TArray<FString>& InOutExcludePathFilters)>;
	static UNREALED_API FGetAdditionalGatherPaths GetAdditionalGatherPaths;

	/** Delegate called during a localization gather to allow code to inject new gather and exclude paths for the given localization target (with context) */
	using FGetAdditionalGatherPathsForContext = TMulticastDelegate<void(const FString& InLocalizationTargetName, const FGatherTextContext& InContext, TArray<FString>& InOutIncludePathFilters, TArray<FString>& InOutExcludePathFilters)>;
	static UNREALED_API FGetAdditionalGatherPathsForContext GetAdditionalGatherPathsForContext;
};

/**
 * Additional options and hooks that can be specified when running the GatherText commandlet embedded within another process
 * @see UGatherTextCommandlet::Execute
 */
struct FGatherTextCommandletEmbeddedContext
{
	/** Optional override for the message of the overall localization slow task */
	TOptional<FText> SlowTaskMessageOverride;

	/** Callback used to perform additional tick tasks during the gather process */
	TFunction<void()> TickCallback;

	/** Callback used to allow user termination of the gather process */
	TFunction<bool()> WasAbortRequestedCallback;

	/** If true, the provided TickCallback and WasAbortRequestedCallback are both thread-safe and we are allowed to run tasks in parallel */
	bool bIsThreadSafe = false;

	bool IsThreadSafe() const
	{
		return bIsThreadSafe || (!TickCallback && !WasAbortRequestedCallback);
	}

	void RunTick() const
	{
		if (TickCallback)
		{
			TickCallback();
		}
	}

	bool ShouldAbort() const
	{
		return WasAbortRequestedCallback && WasAbortRequestedCallback();
	}
};

/**
 * The GatherText commandlet runs its steps over multiple sequential phases that may contain separate sets of sequential or parallel steps.
 * This enum defines which phases are available, and allows the sub-commandlets to define which phase they need to run in.
 * The phases run in the below order, up-to NumPhases. Sequential steps run before parallel steps within the same phase.
 */
enum class EGatherTextCommandletPhase : uint8
{
	/** Runs before the Initialize phase starts */
	PreInitialize = 0,
	/** The main Initialize phase (eg, to perform initialization needed by the other phases) */
	Initialize,
	/** Runs after the Initialize phase ends */
	PostInitialize,

	/** Runs before the UpdateManifests phase starts */
	PreUpdateManifests,
	/** The main UpdateManifests phase, where text is harvested and added to GatherManifestHelper, and the manifest files are updated on-disk */
	UpdateManifests,
	/** Runs after the UpdateManifests phase ends */
	PostUpdateManifests,

	/** Runs before the UpdateArchives phase starts */
	PreUpdateArchives,
	/** The main UpdateArchives phase, where the archive files are updated on-disk from the current manifest state */
	UpdateArchives,
	/** Runs after the UpdateArchives phase ends */
	PostUpdateArchives,

	/** Runs before the Import phase starts */
	PreImport,
	/** The main Import phase, where the archive files are updated on-disk from external file data (eg, PO files) */
	Import,
	/** Runs after the Import phase ends */
	PostImport,

	/** Runs before the Export phase starts */
	PreExport,
	/** The main Export phase, where external file data (eg, PO files), are updated from the archives */
	Export,
	/** Runs after the Export phase ends */
	PostExport,

	/** Runs before the Compile phase starts */
	PreCompile,
	/** The main Compile phase, where runtime files (eg, LocRes files), are updated from the archives */
	Compile,
	/** Runs after the Compile phase ends */
	PostCompile,

	/** Runs before the Finalize phase starts */
	PreFinalize,
	/** The main Finalize phase (eg, to perform clean-up or reporting of work done by the other phases) */
	Finalize,
	/** Runs after the Finalize phase ends */
	PostFinalize,

	/** Internal; do not use */
	NumPhases,

	/**
	 * No specific phase has been specified, and this will be scheduled in whichever phase we are currently building.
	 * You should upgrade your commandlet to use a specific phase to ensure it gets sequenced correctly!
	 */
	Undefined,

	/** Internal; do not use */
	FirstPhase = PreInitialize,
};

UNREALED_API const TCHAR* LexToString(EGatherTextCommandletPhase Phase);

/**
 *	UGatherTextCommandletBase: Base class for localization commandlets. Just to force certain behaviors and provide helper functionality. 
 */
UCLASS(MinimalAPI)
class UGatherTextCommandletBase : public UCommandlet
{
	GENERATED_UCLASS_BODY()

public:
	/** Called once before GetPhase to allow the commandlet to compute which phase it needs to run it. Params are the same as are passed to Main. */
	virtual bool ConfigurePhase(const FString& Params) { return true; }
	/** Which phase does this task need to run in? */
	virtual EGatherTextCommandletPhase GetPhase() const { return EGatherTextCommandletPhase::Undefined; }
	/** Can this task run in parallel with other tasks in its phase? If true, a random thread may invoke Main so any external/shared resources used must be thread-safe. */
	virtual bool CanParallelize() const { return false; }

	UNREALED_API void SetEmbeddedContext(const TSharedPtr<const FGatherTextCommandletEmbeddedContext>& InEmbeddedContext);
	UNREALED_API virtual void Initialize( const TSharedRef< FLocTextHelper >& InGatherManifestHelper, const TSharedPtr< FLocalizationSCC >& InSourceControlInfo );
	UNREALED_API virtual void BeginDestroy() override;

	// Wrappers for extracting config values
	UNREALED_API bool GetBoolFromConfig( const TCHAR* Section, const TCHAR* Key, bool& OutValue, const FString& Filename );
	UNREALED_API bool GetStringFromConfig( const TCHAR* Section, const TCHAR* Key, FString& OutValue, const FString& Filename );
	UNREALED_API bool GetPathFromConfig( const TCHAR* Section, const TCHAR* Key, FString& OutValue, const FString& Filename );
	UNREALED_API int32 GetStringArrayFromConfig( const TCHAR* Section, const TCHAR* Key, TArray<FString>& OutArr, const FString& Filename );
	UNREALED_API int32 GetPathArrayFromConfig( const TCHAR* Section, const TCHAR* Key, TArray<FString>& OutArr, const FString& Filename );

	/**
	 * Read an ordered path filter list, resolving the localization path tokens in each pattern.
	 * Malformed entries are logged and cause a false return; the valid filters are still returned.
	 */
	UNREALED_API bool GetPathFiltersFromConfig( const TCHAR* Section, const TCHAR* Key, TArray<FOrderedPathMatcher::FPathFilter>& OutPathFilters, const FString& Filename );

	// Utilities for split platform detection
	UNREALED_API bool IsSplitPlatformName(const FName InPlatformName) const;
	UNREALED_API bool ShouldSplitPlatformForPath(const FString& InPath, FName* OutPlatformName = nullptr) const;
	UNREALED_API FName GetSplitPlatformNameFromPath(const FString& InPath) const;

	// Utility to get the correct base path (engine or project) for the current environment
	static UNREALED_API const FString& GetProjectBasePath();

	/**
	 * Returns true if this commandlet should run during a dry run (-DryRun).
	 * A dry run changes none of the real files: what UE::Localization::FileUtil::WriteFileIfModified writes goes to a
	 * _dryrun file beside the real one, which later steps read in its place. A commandlet that writes only that way,
	 * and changes nothing else (revision control, assets, other files), can return true; any other should be skipped.
	 */
	virtual bool ShouldRunInDryRun(const TArray<FString>& Switches, const TMap<FString, FString>& ParamVals) const
	{
		// Forwards to the deprecated name so a commandlet that still overrides it keeps its behaviour
		PRAGMA_DISABLE_DEPRECATION_WARNINGS
		return ShouldRunInPreview(Switches, ParamVals);
		PRAGMA_ENABLE_DEPRECATION_WARNINGS
	}

	UE_DEPRECATED(6.0, "-Preview is now -DryRun: override ShouldRunInDryRun instead.")
	virtual bool ShouldRunInPreview(const TArray<FString>& Switches, const TMap<FString, FString>& ParamVals) const
	{
		return false;
	}

	/** Whether the switches ask for a dry run, through -DryRun or its deprecated name -Preview. */
	static UNREALED_API bool IsDryRun(const TArray<FString>& Switches);

	/**
	 * Returns true if this step can take part in an incremental gather (-IncrementalGather), ie, it can update the manifest from only the
	 * files that changed since the gather revision.
	 * Only steps that run up-to the UpdateManifests phase are asked: later steps work from the manifest and archives, so they're unaffected.
	 * A target with a step that returns false is always gathered in full.
	 */
	virtual bool CanGatherIncrementally() const
	{
		return false;
	}

	/**
	 * For an incremental gather: set what this step needs to only gather what changed since its target was last gathered, before the step
	 * runs. Not set (null) when the target is gathered in full.
	 */
	void SetIncrementalGatherContext(TSharedPtr<FGatherTextIncrementalGatherContext> InIncrementalGatherContext)
	{
		ensureMsgf(!InIncrementalGatherContext || CanGatherIncrementally(), TEXT("%s can't gather incrementally"), *GetClass()->GetName());
		IncrementalGatherContext = MoveTemp(InIncrementalGatherContext);
	}

	/** True when this step gathers incrementally: it can, and an incremental gather context was set */
	bool IsGatheringIncrementally() const
	{
		return IncrementalGatherContext.IsValid() && CanGatherIncrementally();
	}

	/**
	 * Set the Sites of the target's manifest, which the steps that add text to the manifest record every Site of their text in, and which
	 * GenerateGatherManifest saves next to the manifest (see UE::GatherText::FTextSites), before the step runs.
	 * Every step of a target shares it, for full and incremental gathers alike.
	 */
	void SetTextSites(TSharedPtr<UE::GatherText::FTextSites> InTextSites)
	{
		TextSites = MoveTemp(InTextSites);
	}

protected:
	void ResolveLocalizationPath(FString& InOutPath);

	/** True when gathers should filter paths with the ordered PathFilters config key rather than the legacy include and exclude arrays. */
	UE_INTERNAL UNREALED_API bool ShouldUseOrderedPathMatcher() const;

	/**
	 * Broadcast the additional gather paths delegate and fold the injected paths into the given filter list.
	 * Injected includes prepend and injected excludes append, so an authored exclude still beats an injected
	 * include, and a plugin owning its own localization target cannot be re-admitted by an authored include.
	 */
	UE_INTERNAL UNREALED_API void AppendAdditionalGatherPathFilters( const FGatherTextContext& InContext, TArray<FOrderedPathMatcher::FPathFilter>& InOutPathFilters ) const;

	/**
	 * For an incremental gather: get which of the given files (absolute, normalized paths) changed since the gather revision, using the revision
	 * control of the gather (SourceControlInfo, which an incremental gather requires).
	 * If they can't be listed, every file is considered changed (with a warning): the step then gathers them all again, which the merge with
	 * the previous manifest handles like a full gather of the step.
	 * Note: Only the changes submitted between the gather revision and the workspace revision are listed; local changes in the workspace aren't,
	 * so an incremental gather needs a workspace synced to the workspace revision, without local changes.
	 */
	UE_INTERNAL UNREALED_API TSet<FString> GetIncrementalGatherChangedFiles( const TArray<FString>& InFiles ) const;

	/**
	 * For an incremental gather: keep the files that changed since the gather revision, of the given files that this step filtered in, and
	 * report both to the incremental gather context (see GetIncrementalGatherChangedFiles).
	 */
	UE_INTERNAL UNREALED_API void KeepIncrementalGatherChangedFiles( TArray<FString>& InOutFiles ) const;

	/** For an incremental gather: report to the incremental gather context the packages that this step filtered in, and those it gathers again */
	UE_INTERNAL UNREALED_API void ReportIncrementalGatherPackages( const TSet<FName>& InFilteredPackages, const TSet<FName>& InGatheredPackages ) const;

	/**
	 * Add a gathered text to the manifest (see FLocTextHelper::AddSourceText), and record its Site, which its source location names (see
	 * UE::GatherText::GetSourceLocationSite): for the steps whose source location names the package or file they gathered the text from.
	 */
	UE_INTERNAL UNREALED_API bool AddGatheredSourceText( const FLocKey& InNamespace, const FLocItem& InSource, const FManifestContext& InContext, const FString* InDescription = nullptr );

	/** Add a gathered text to the manifest (see FLocTextHelper::AddSourceText), and record the given Site for it */
	UE_INTERNAL UNREALED_API bool AddGatheredSourceText( const FLocKey& InNamespace, const FLocItem& InSource, const FManifestContext& InContext, const UE::GatherText::FTextSite& InSite, const FString* InDescription = nullptr );

	static FName GetSplitPlatformNameFromPath_Static(const FString& InPath, const TMap<FName, FString>& InSplitPlatforms);

	TSharedPtr<const FGatherTextCommandletEmbeddedContext> EmbeddedContext;

	TSharedPtr< FLocTextHelper > GatherManifestHelper;

	TSharedPtr< FLocalizationSCC > SourceControlInfo;

	/** For an incremental gather: what this step needs to only gather what changed, and reports, or null if its target is gathered in full */
	TSharedPtr<FGatherTextIncrementalGatherContext> IncrementalGatherContext;

	/** The Sites of the target's manifest, which this step records the Sites of its text in, or null when it isn't run by GatherText */
	TSharedPtr<UE::GatherText::FTextSites> TextSites;

	/** Mapping from platform name to the path marker for that platform */
	TMap<FName, FString> SplitPlatforms;

	// Common params and switches among all text gathering commandlets 
	static UNREALED_API const TCHAR* ConfigParam;
	static UNREALED_API const TCHAR* EnableSourceControlSwitch;
	static UNREALED_API const TCHAR* DisableSubmitSwitch;
	static UNREALED_API const TCHAR* DryRunSwitch;
	UE_DEPRECATED(6.0, "-Preview is now -DryRun: use DryRunSwitch, or IsDryRun to accept both.")
	static UNREALED_API const TCHAR* PreviewSwitch;
	static UNREALED_API const TCHAR* DisableDryRunStartCleanupSwitch;
	static UNREALED_API const TCHAR* EnableDryRunEndCleanupSwitch;
	static UNREALED_API const TCHAR* GatherTypeParam;
	static UNREALED_API const TCHAR* SkipNestedMacroPrepassSwitch;
	static UNREALED_API const TCHAR* WorkspaceRevisionParam;
	static UNREALED_API const TCHAR* IncrementalGatherSwitch;

private:
	UNREALED_API virtual void CreateCustomEngine(const FString& Params) override ; //Disallow other text commandlets to make their own engine.	
};
