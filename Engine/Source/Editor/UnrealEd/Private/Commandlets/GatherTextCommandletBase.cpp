// Copyright Epic Games, Inc. All Rights Reserved.

#include "Commandlets/GatherTextCommandletBase.h"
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
const TCHAR* UGatherTextCommandletBase::PreviewSwitch = TEXT("Preview");
const TCHAR* UGatherTextCommandletBase::GatherTypeParam = TEXT("GatherType");
const TCHAR* UGatherTextCommandletBase::SkipNestedMacroPrepassSwitch = TEXT("SkipNestedMacroPrepass");
const TCHAR* UGatherTextCommandletBase::WorkspaceRevisionParam = TEXT("WorkspaceRevision");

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

const FString& UGatherTextCommandletBase::GetProjectBasePath()
{
	static const FString ProjectBasePath = FApp::HasProjectName() ? FPaths::ProjectDir() : FPaths::EngineDir();
	return ProjectBasePath;
}
