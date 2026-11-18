// Copyright Epic Games, Inc. All Rights Reserved.

#include "Commandlets/GatherTextCommandletBase.h"
#include "GatherTextChangedFiles.h"
#include "GatherTextLocRecord.h"
#include "HAL/IConsoleManager.h"
#include "Misc/App.h"
#include "Misc/Paths.h"
#include "Misc/ConfigCacheIni.h"
#include "Misc/PackageName.h"
#include "ISourceControlOperation.h"
#include "SourceControlOperations.h"
#include "ISourceControlModule.h"
#include "EngineGlobals.h"
#include "AssetRegistry/AssetData.h"
#include "Editor.h"
#include "AssetRegistry/IAssetRegistry.h"
#include "AssetRegistry/ARFilter.h"
#include "PackageHelperFunctions.h"
#include "ObjectTools.h"
#include "Logging/StructuredLog.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(GatherTextCommandletBase)

DEFINE_LOG_CATEGORY_STATIC(LogGatherTextCommandletBase, Log, All);

namespace UE::GatherText::Private
{

static constexpr int32 LocalizationLogIdentifier = 304;

/** Make a path absolute and normalized, as revision control lists changed files */
static FString NormalizeGatherPath(const FString& InPath)
{
	FString Path = FPaths::ConvertRelativePathToFull(InPath);
	FPaths::NormalizeFilename(Path);
	return Path;
}

static bool bUseOrderedPathMatcher = false;
static FAutoConsoleVariableRef CVarUseOrderedPathMatcher(
	TEXT("Localization.GatherText.UseOrderedPathMatcher"),
	bUseOrderedPathMatcher,
	TEXT("Filter gathered paths with the ordered PathFilters config key under last-match-wins, rather than the legacy IncludePathFilters and ExcludePathFilters arrays."));

}

FGatherTextDelegates::FGetAdditionalGatherPaths FGatherTextDelegates::GetAdditionalGatherPaths;
FGatherTextDelegates::FGetAdditionalGatherPathsForContext FGatherTextDelegates::GetAdditionalGatherPathsForContext;

const TCHAR* LexToString(EGatherTextCommandletPhase Phase)
{
#define GATHERTEXTPHASETOSTRING(PhaseName) case EGatherTextCommandletPhase::PhaseName: return TEXT(#PhaseName)
	switch (Phase)
	{
		GATHERTEXTPHASETOSTRING(PreInitialize);
		GATHERTEXTPHASETOSTRING(Initialize);
		GATHERTEXTPHASETOSTRING(PostInitialize);
		GATHERTEXTPHASETOSTRING(PreUpdateManifests);
		GATHERTEXTPHASETOSTRING(UpdateManifests);
		GATHERTEXTPHASETOSTRING(PostUpdateManifests);
		GATHERTEXTPHASETOSTRING(PreUpdateArchives);
		GATHERTEXTPHASETOSTRING(UpdateArchives);
		GATHERTEXTPHASETOSTRING(PostUpdateArchives);
		GATHERTEXTPHASETOSTRING(PreImport);
		GATHERTEXTPHASETOSTRING(Import);
		GATHERTEXTPHASETOSTRING(PostImport);
		GATHERTEXTPHASETOSTRING(PreExport);
		GATHERTEXTPHASETOSTRING(Export);
		GATHERTEXTPHASETOSTRING(PostExport);
		GATHERTEXTPHASETOSTRING(PreCompile);
		GATHERTEXTPHASETOSTRING(Compile);
		GATHERTEXTPHASETOSTRING(PostCompile);
		GATHERTEXTPHASETOSTRING(PreFinalize);
		GATHERTEXTPHASETOSTRING(Finalize);
		GATHERTEXTPHASETOSTRING(PostFinalize);
		GATHERTEXTPHASETOSTRING(Undefined);
		default:
			break;
	}
#undef GATHERTEXTPHASETOSTRING

	checkf(false, TEXT("Unknown EGatherTextCommandletPhase!"));
	return TEXT("Unknown");
}

//////////////////////////////////////////////////////////////////////////
//UGatherTextCommandletBase

const TCHAR* UGatherTextCommandletBase::ConfigParam = TEXT("Config");
const TCHAR* UGatherTextCommandletBase::EnableSourceControlSwitch = TEXT("EnableSCC");
const TCHAR* UGatherTextCommandletBase::DisableSubmitSwitch = TEXT("DisableSCCSubmit");
const TCHAR* UGatherTextCommandletBase::DryRunSwitch = TEXT("DryRun");
PRAGMA_DISABLE_DEPRECATION_WARNINGS
const TCHAR* UGatherTextCommandletBase::PreviewSwitch = TEXT("Preview");
PRAGMA_ENABLE_DEPRECATION_WARNINGS
const TCHAR* UGatherTextCommandletBase::DisableDryRunStartCleanupSwitch = TEXT("DisableDryRunStartCleanup");
const TCHAR* UGatherTextCommandletBase::EnableDryRunEndCleanupSwitch = TEXT("EnableDryRunEndCleanup");
const TCHAR* UGatherTextCommandletBase::GatherTypeParam = TEXT("GatherType");
const TCHAR* UGatherTextCommandletBase::SkipNestedMacroPrepassSwitch = TEXT("SkipNestedMacroPrepass");
const TCHAR* UGatherTextCommandletBase::WorkspaceRevisionParam = TEXT("WorkspaceRevision");
const TCHAR* UGatherTextCommandletBase::IncrementalGatherSwitch = TEXT("IncrementalGather");

UGatherTextCommandletBase::UGatherTextCommandletBase(const FObjectInitializer& ObjectInitializer)
	: Super(ObjectInitializer)
{
	ShowErrorCount = false;

	if (HasAnyFlags(RF_ClassDefaultObject))
	{
		// Wrapper to call the older GetAdditionalGatherPaths callback
		FGatherTextDelegates::GetAdditionalGatherPathsForContext.AddStatic([](const FString& InLocalizationTargetName, const FGatherTextContext& InContext, TArray<FString>& InOutIncludePathFilters, TArray<FString>& InOutExcludePathFilters)
		{
			FGatherTextDelegates::GetAdditionalGatherPaths.Broadcast(InLocalizationTargetName, InOutIncludePathFilters, InOutExcludePathFilters);
		});
	}
}

void UGatherTextCommandletBase::SetEmbeddedContext(const TSharedPtr<const FGatherTextCommandletEmbeddedContext>& InEmbeddedContext)
{
	EmbeddedContext = InEmbeddedContext;
}

void UGatherTextCommandletBase::Initialize( const TSharedRef< FLocTextHelper >& InGatherManifestHelper, const TSharedPtr< FLocalizationSCC >& InSourceControlInfo )
{
	GatherManifestHelper = InGatherManifestHelper;
	SourceControlInfo = InSourceControlInfo;

	// Cache the split platform info
	SplitPlatforms.Reset();
	if (InGatherManifestHelper->ShouldSplitPlatformData())
	{
		for (const FString& SplitPlatformName : InGatherManifestHelper->GetPlatformsToSplit())
		{
			SplitPlatforms.Add(*SplitPlatformName, FString::Printf(TEXT("/%s/"), *SplitPlatformName));
		}
		SplitPlatforms.KeySort(FNameLexicalLess());
	}
}

void UGatherTextCommandletBase::BeginDestroy()
{
	Super::BeginDestroy();

	GatherManifestHelper.Reset();
	SourceControlInfo.Reset();
}

void UGatherTextCommandletBase::CreateCustomEngine(const FString& Params)
{
	GEngine = GEditor = NULL;//Force a basic default engine. 
}

bool UGatherTextCommandletBase::IsDryRun(const TArray<FString>& Switches)
{
	PRAGMA_DISABLE_DEPRECATION_WARNINGS
	return Switches.Contains(DryRunSwitch) || Switches.Contains(PreviewSwitch);
	PRAGMA_ENABLE_DEPRECATION_WARNINGS
}

bool UGatherTextCommandletBase::IsSplitPlatformName(const FName InPlatformName) const
{
	return SplitPlatforms.Contains(InPlatformName);
}

bool UGatherTextCommandletBase::ShouldSplitPlatformForPath(const FString& InPath, FName* OutPlatformName) const
{
	const FName SplitPlatformName = GetSplitPlatformNameFromPath(InPath);
	if (OutPlatformName)
	{
		*OutPlatformName = SplitPlatformName;
	}
	return !SplitPlatformName.IsNone();
}

FName UGatherTextCommandletBase::GetSplitPlatformNameFromPath(const FString& InPath) const
{
	return GetSplitPlatformNameFromPath_Static(InPath, SplitPlatforms);
}

FName UGatherTextCommandletBase::GetSplitPlatformNameFromPath_Static(const FString& InPath, const TMap<FName, FString>& InSplitPlatforms)
{
	for (const auto& Pair : InSplitPlatforms)
	{
		if (InPath.Contains(Pair.Value))
		{
			return Pair.Key;
		}
	}
	return FName();
}

bool UGatherTextCommandletBase::GetBoolFromConfig( const TCHAR* Section, const TCHAR* Key, bool& OutValue, const FString& Filename )
{
	bool bSuccess = GConfig->GetBool( Section, Key, OutValue, Filename );
	
	if( !bSuccess )
	{
		bSuccess = GConfig->GetBool( TEXT("CommonSettings"), Key, OutValue, Filename );
	}
	return bSuccess;
}

bool UGatherTextCommandletBase::GetStringFromConfig( const TCHAR* Section, const TCHAR* Key, FString& OutValue, const FString& Filename )
{
	bool bSuccess = GConfig->GetString( Section, Key, OutValue, Filename );

	if( !bSuccess )
	{
		bSuccess = GConfig->GetString( TEXT("CommonSettings"), Key, OutValue, Filename );
	}
	return bSuccess;
}

void UGatherTextCommandletBase::ResolveLocalizationPath(FString& InOutPath)
{
	static const FString AbsoluteEnginePath = FPaths::ConvertRelativePathToFull(FPaths::EngineDir()) / FString();
	static const FString AbsoluteProjectPath = FPaths::ConvertRelativePathToFull(FPaths::ProjectDir()) / FString();

	InOutPath.ReplaceInline(TEXT("%LOCENGINEROOT%"), *AbsoluteEnginePath, ESearchCase::CaseSensitive);
	InOutPath.ReplaceInline(TEXT("%LOCPROJECTROOT%"), *AbsoluteProjectPath, ESearchCase::CaseSensitive);

	if (FPaths::IsRelative(InOutPath))
	{
		static const FString AbsoluteTargetPath = FPaths::ConvertRelativePathToFull(UGatherTextCommandletBase::GetProjectBasePath()) / FString();

		InOutPath.InsertAt(0, AbsoluteTargetPath);
	}

	FPaths::CollapseRelativeDirectories(InOutPath);
}

bool UGatherTextCommandletBase::GetPathFromConfig( const TCHAR* Section, const TCHAR* Key, FString& OutValue, const FString& Filename )
{
	const bool bSuccess = GetStringFromConfig( Section, Key, OutValue, Filename );
	if (bSuccess)
	{
		ResolveLocalizationPath(OutValue);
	}
	return bSuccess;
}

int32 UGatherTextCommandletBase::GetStringArrayFromConfig( const TCHAR* Section, const TCHAR* Key, TArray<FString>& OutArr, const FString& Filename )
{
	int32 count = GConfig->GetArray( Section, Key, OutArr, Filename );

	if( count == 0 )
	{
		count = GConfig->GetArray( TEXT("CommonSettings"), Key, OutArr, Filename );
	}
	return count;
}

int32 UGatherTextCommandletBase::GetPathArrayFromConfig( const TCHAR* Section, const TCHAR* Key, TArray<FString>& OutArr, const FString& Filename )
{
	int32 count = GetStringArrayFromConfig( Section, Key, OutArr, Filename );

	for (FString& Path : OutArr)
	{
		ResolveLocalizationPath(Path);
	}

	return count;
}

bool UGatherTextCommandletBase::GetPathFiltersFromConfig( const TCHAR* Section, const TCHAR* Key, TArray<FOrderedPathMatcher::FPathFilter>& OutPathFilters, const FString& Filename )
{
	TArray<FString> Entries;
	GetStringArrayFromConfig( Section, Key, Entries, Filename );

	TArray<FString> InvalidEntries;
	FOrderedPathMatcher::FPathFilter::ParsePathFilters( Entries, OutPathFilters, InvalidEntries );

	for (const FString& InvalidEntry : InvalidEntries)
	{
		UE_LOGFMT(LogGatherTextCommandletBase, Error, "{key} entry '{entry}' in section {section} must be a pattern prefixed with '+' to include or '-' to exclude.",
			("key", Key),
			("entry", InvalidEntry),
			("section", Section),
			("id", UE::GatherText::Private::LocalizationLogIdentifier)
		);
	}

	for (FOrderedPathMatcher::FPathFilter& PathFilter : OutPathFilters)
	{
		ResolveLocalizationPath(PathFilter.Pattern);
	}

	return InvalidEntries.IsEmpty();
}

bool UGatherTextCommandletBase::ShouldUseOrderedPathMatcher() const
{
	return UE::GatherText::Private::bUseOrderedPathMatcher;
}

void UGatherTextCommandletBase::AppendAdditionalGatherPathFilters( const FGatherTextContext& InContext, TArray<FOrderedPathMatcher::FPathFilter>& InOutPathFilters ) const
{
	// Note: listeners only append, so the scratch arrays come back holding just the injected paths.
	TArray<FString> InjectedIncludePaths;
	TArray<FString> InjectedExcludePaths;
	FGatherTextDelegates::GetAdditionalGatherPathsForContext.Broadcast(GatherManifestHelper->GetTargetName(), InContext, InjectedIncludePaths, InjectedExcludePaths);

	TArray<FOrderedPathMatcher::FPathFilter> InjectedIncludeFilters;
	InjectedIncludeFilters.Reserve(InjectedIncludePaths.Num());
	for (FString& InjectedIncludePath : InjectedIncludePaths)
	{
		if (!InjectedIncludePath.IsEmpty())
		{
			InjectedIncludeFilters.Emplace(MoveTemp(InjectedIncludePath), FOrderedPathMatcher::EPathFilterType::Include);
		}
	}
	InOutPathFilters.Insert(MoveTemp(InjectedIncludeFilters), 0);

	for (FString& InjectedExcludePath : InjectedExcludePaths)
	{
		if (!InjectedExcludePath.IsEmpty())
		{
			InOutPathFilters.Emplace(MoveTemp(InjectedExcludePath), FOrderedPathMatcher::EPathFilterType::Exclude);
		}
	}
}

TSet<FString> UGatherTextCommandletBase::GetIncrementalGatherChangedFiles( const TArray<FString>& InFiles ) const
{
	check(IncrementalGatherContext && SourceControlInfo);

	TSet<FString> ChangedFiles;

	TArray<FGetChangedFiles::FChangedFile> ChangedFileInfos;
	if (FText Error; !UE::GatherText::GetChangedFiles(*SourceControlInfo, IncrementalGatherContext->GatherRevision, IncrementalGatherContext->WorkspaceRevision, InFiles, ChangedFileInfos, Error))
	{
		UE_LOGFMT(LogGatherTextCommandletBase, Warning, "Incremental gather: {class} couldn't list the files changed since the gather revision '{gatherRevision}' ({error}), so it gathers all its {count} files again.",
			("class", *GetClass()->GetName()),
			("gatherRevision", *IncrementalGatherContext->GatherRevision),
			("error", *Error.ToString()),
			("count", InFiles.Num()),
			("id", UE::GatherText::Private::LocalizationLogIdentifier)
		);

		return TSet<FString>(InFiles);
	}

	ChangedFiles.Reserve(ChangedFileInfos.Num());
	for (FGetChangedFiles::FChangedFile& ChangedFileInfo : ChangedFileInfos)
	{
		ChangedFiles.Add(MoveTemp(ChangedFileInfo.Filename));
	}
	return ChangedFiles;
}

void UGatherTextCommandletBase::KeepIncrementalGatherChangedFiles( TArray<FString>& InOutFiles ) const
{
	check(IncrementalGatherContext);

	// The files are compared and reported as absolute, normalized paths, but kept as the step had them
	TArray<FString> Filenames;
	Filenames.Reserve(InOutFiles.Num());
	for (const FString& File : InOutFiles)
	{
		Filenames.Add(UE::GatherText::Private::NormalizeGatherPath(File));
	}

	const TSet<FString> ChangedFiles = GetIncrementalGatherChangedFiles(Filenames);
	IncrementalGatherContext->FilteredFiles.Append(Filenames);
	IncrementalGatherContext->GatheredFiles.Append(ChangedFiles);

	// Keep the files that changed, in the order the step had them
	const int32 NumFilteredFiles = InOutFiles.Num();
	int32 NumKeptFiles = 0;
	for (int32 FileIndex = 0; FileIndex < NumFilteredFiles; ++FileIndex)
	{
		if (ChangedFiles.Contains(Filenames[FileIndex]))
		{
			InOutFiles.Swap(NumKeptFiles++, FileIndex);
		}
	}
	InOutFiles.SetNum(NumKeptFiles);

	UE_LOGFMT(LogGatherTextCommandletBase, Display, "Incremental gather: {class} gathers again the {changedCount} of its {filteredCount} files that changed since the gather revision '{gatherRevision}'.",
		("class", *GetClass()->GetName()),
		("changedCount", InOutFiles.Num()),
		("filteredCount", NumFilteredFiles),
		("gatherRevision", *IncrementalGatherContext->GatherRevision),
		("id", UE::GatherText::Private::LocalizationLogIdentifier)
	);
}

void UGatherTextCommandletBase::ReportIncrementalGatherPackages( const TSet<FName>& InFilteredPackages, const TSet<FName>& InGatheredPackages ) const
{
	check(IncrementalGatherContext);

	for (const FName FilteredPackage : InFilteredPackages)
	{
		IncrementalGatherContext->FilteredPackages.Add(FilteredPackage.ToString());
	}
	for (const FName GatheredPackage : InGatheredPackages)
	{
		IncrementalGatherContext->GatheredPackages.Add(GatheredPackage.ToString());
	}
}

bool UGatherTextCommandletBase::AddGatheredSourceText( const FLocKey& InNamespace, const FLocItem& InSource, const FManifestContext& InContext, const FString* InDescription )
{
	const bool bAdded = GatherManifestHelper->AddSourceText(InNamespace, InSource, InContext, InDescription);

	// Recorded even when a conflict with the text of another Site isn't added: the Site still has the text (a full gather would find it there).
	// A source location that names no Site has its text kept by an incremental gather (see UE::GatherText::MergePreviousManifest).
	if (TextSites)
	{
		TextSites->AddFromSourceLocation(InNamespace, InContext);
	}
	return bAdded;
}

bool UGatherTextCommandletBase::AddGatheredSourceText( const FLocKey& InNamespace, const FLocItem& InSource, const FManifestContext& InContext, const UE::GatherText::FTextSite& InSite, const FString* InDescription )
{
	const bool bAdded = GatherManifestHelper->AddSourceText(InNamespace, InSource, InContext, InDescription);
	if (TextSites)
	{
		TextSites->Add(InSite, UE::GatherText::FManifestTextId(InNamespace, InContext));
	}
	return bAdded;
}

const FString& UGatherTextCommandletBase::GetProjectBasePath()
{
	static const FString ProjectBasePath = FApp::HasProjectName() ? FPaths::ProjectDir() : FPaths::EngineDir();
	return ProjectBasePath;
}
