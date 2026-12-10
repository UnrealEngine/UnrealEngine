// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Cooker/GlobalCookArtifact.h"

#include "Algo/Sort.h"
#include "AssetRegistry/AssetData.h"
#include "AssetRegistry/AssetRegistryModule.h"
#include "AssetRegistry/IAssetRegistry.h"
#include "Containers/Array.h"
#include "Containers/Map.h"
#include "Containers/Set.h"
#include "Cooker/CookArtifactView.h"
#include "Cooker/CookDirector.h"
#include "Cooker/CookPlatformManager.h"
#include "Cooker/CookTypes.h"
#include "Serialization/CompactBinaryWriter.h"
#include "CookOnTheSide/CookLog.h"
#include "Interfaces/ITargetPlatform.h"
#include "Logging/LogMacros.h"
#include "Logging/StructuredLog.h"
#include "Misc/ConfigAccessTracking.h"
#include "Misc/StringBuilder.h"
#include "Serialization/CookedPropertyOrder.h"
#include "Templates/UniquePtr.h"
#include "UObject/CookedScriptPathAliases.h"
#include "UObject/ICookInfo.h"
#include "UObject/NameTypes.h"

namespace UE::Cook
{

FGlobalCookArtifact::FGlobalCookArtifact(FCookDirector& InCooker)
	: Cooker(InCooker)
{
}

FString FGlobalCookArtifact::GetArtifactName() const
{
	return FString(TEXT("global"));
}

static const TCHAR* TEXT_CookSettings(TEXT("CookSettings"));
static const TCHAR* TEXT_CookInProgress(TEXT("CookInProgress"));
// Temporary cooked layout lists, stored only when set so that cooks without them are not invalidated
static FName CookedScriptPathAliasesName(TEXT("CookedScriptPathAliases"));
static FName CookedPropertyOrderName(TEXT("CookedPropertyOrder"));

// TODO: Move into GlobalCookArtifact.cpp after review
FConfigFile FGlobalCookArtifact::CalculateCurrentSettings(ICookInfo& CookInfo, const ITargetPlatform* TargetPlatform)
{
	TMap<FName, FString> CookSettingStrings;
	const FName NAME_CookMode(TEXT("CookMode"));

	CookSettingStrings.Add(FName(TEXT("Version")), TEXT("21F52B9EDD4D456AB1AF381CA172BD28"));
	CookSettingStrings.Add(FName(TEXT("DependencyTrackingEnabled")), ::LexToString(Cooker.bDependencyTrackingEnabled));

	// Store the CookIncrementalVersion in the global settings, so that it will cause deletion of all artifacts
	// when it changes, in addition to invalidating all cooked packages.
	CookSettingStrings.Add(FName(TEXT("CookIncrementalVersion")), CookIncrementalVersion.ToString());
	CookSettingStrings.Add(FName(TEXT("ProjectCookIncrementalVersion")), ProjectCookIncrementalVersion.ToString());

	if (CookInfo.GetCookType() == ECookType::ByTheBook)
	{
		CookSettingStrings.Add(NAME_CookMode, TEXT("CookByTheBook"));
		CookSettingStrings.Add(FName(TEXT("DLCName")), CookInfo.GetDLCName());
		if (!CookInfo.GetDLCName().IsEmpty() || !CookInfo.GetCreateReleaseVersion().IsEmpty())
		{
			CookSettingStrings.Add(FName(TEXT("BasedOnReleaseVersion")), CookInfo.GetBasedOnReleaseVersion());
		}
	}
	else
	{
		check(CookInfo.GetCookType() == ECookType::OnTheFly);
		CookSettingStrings.Add(NAME_CookMode, TEXT("CookOnTheFly"));
	}

	// A hash, since the list of moved types can be long
	const FString Aliases = UE::CookedScriptPathAliases::GetAliasesString();
	if (!Aliases.IsEmpty())
	{
		CookSettingStrings.Add(CookedScriptPathAliasesName, FString(WriteToString<64>(FXxHash64::HashBuffer(*Aliases, Aliases.Len() * sizeof(TCHAR)))));
	}
	FString PropertyMoves = UE::CookedPropertyOrder::GetMovesString();
	if (!PropertyMoves.IsEmpty())
	{
		CookSettingStrings.Add(CookedPropertyOrderName, MoveTemp(PropertyMoves));
	}

	CookSettingStrings.Add(FName(TEXT_CookInProgress), TEXT("true"));

	FConfigSection ConfigSection;
	FConfigFile ConfigFile;
	for (TPair<FName, FString>& CurrentSetting : CookSettingStrings)
	{
		ConfigSection.Add(CurrentSetting.Key, FConfigValue(MoveTemp(CurrentSetting.Value)));
	}
	ConfigFile.Add(TEXT_CookSettings, MoveTemp(ConfigSection));
	return ConfigFile;
}

void FGlobalCookArtifact::CompareSettings(Artifact::FCompareSettingsContext& Context)
{
	// For the global settings, we only use RequestFullRecook; we have no files to invalidate.
	const ITargetPlatform* TargetPlatform = Context.GetTargetPlatform();

	const FConfigSection* PreviousSettings = Context.GetPrevious().FindSection(TEXT_CookSettings);
	if (PreviousSettings == nullptr)
	{
		UE_LOGF(LogCook, Display, "Cook invalidated for platform %ls because CookSettings file %ls is invalid. Clearing previously cooked packages.",
			*TargetPlatform->PlatformName(), *Context.GetPreviousFileName());
		Context.RequestFullRecook(true);
		return;
	}

	const FName CookInProgressName(TEXT_CookInProgress);

	const FConfigSection* CurrentSettings = Context.GetCurrent().FindSection(TEXT_CookSettings);
	check(CurrentSettings);
	for (const TPair<FName, FConfigValue>& CurrentSetting : *CurrentSettings)
	{
		if (CurrentSetting.Key == CookInProgressName)
		{
			continue;
		}
		const FConfigValue* PreviousSetting = PreviousSettings->Find(CurrentSetting.Key);
		if (!PreviousSetting || PreviousSetting->GetValue() != CurrentSetting.Value.GetValue())
		{
			UE_LOGF(LogCook, Display, "Cook invalidated for platform %ls because %ls has changed. Old: %ls, New: %ls. Clearing previously cooked packages.",
				*TargetPlatform->PlatformName(), *CurrentSetting.Key.ToString(),
				PreviousSetting ? *PreviousSetting->GetValue() : TEXT(""),
				*CurrentSetting.Value.GetValue());
			Context.RequestFullRecook(true);
			return;
		}
	}
	for (FName ListName : { CookedScriptPathAliasesName, CookedPropertyOrderName })
	{
		if (!CurrentSettings->Find(ListName) && PreviousSettings->Find(ListName))
		{
			UE_LOGF(LogCook, Display, "Cook invalidated for platform %ls because the [%ls] list was removed. Clearing previously cooked packages.",
				*TargetPlatform->PlatformName(), *ListName.ToString());
			Context.RequestFullRecook(true);
			return;
		}
	}

	if (GIsBuildMachine)
	{
		bool bCookInProgress;
		if (Context.GetPrevious().GetBool(TEXT_CookSettings, TEXT_CookInProgress, bCookInProgress) && bCookInProgress)
		{
			UE_LOGF(LogCook, Display, "Cook invalidated for platform %ls because the previous cook crashed (or otherwise did not report completion)." " CookSettings file %ls still has [%ls]:%ls=true. Clearing previously cooked packages.",
				*TargetPlatform->PlatformName(), *Context.GetPreviousFileName(), TEXT_CookSettings, TEXT_CookInProgress);
			Context.RequestFullRecook(true);
			return;
		}
	}

	if (!TryLoadPreviousAssetRegistry(Context))
	{
		// Log and RequestFullRecook was issued by TryLoadPreviousAssetRegistry.
		return;
	}
}

bool FGlobalCookArtifact::TryLoadPreviousAssetRegistry(Artifact::FCompareSettingsContext& Context)
{
	// Load the previous asset registry; if we cannot load it then we are missing required data for all packages
	// and will need to do a full recook. After loading the PreviousAssetRegistry we hand it over during
	// PopulateCookedPackages to the AssetRegistryGenerator for update during the cook and writing at end of cook.
	const ITargetPlatform* TargetPlatform = Context.GetTargetPlatform();
	FString PreviousAssetRegistryFile = FPaths::Combine(
		Context.GetCookInfo().GetCookMetadataOutputFolder(TargetPlatform), GetDevelopmentAssetRegistryFilename());

	TUniquePtr<FArchive> Reader(Context.GetArtifactReader().CreateFileReader(*PreviousAssetRegistryFile));

	if (!Reader)
	{
		UE_LOGFMT(LogCook, Display, "Cook invalidated for platform {Platform} because the previous AssetRegistry is not available. "
			"Unable to load '{AssetRegistryFile}'. Clearing previously cooked packages.",
			*TargetPlatform->PlatformName(), *PreviousAssetRegistryFile);
		Context.RequestFullRecook(true);
		return false;
	}

	TUniquePtr<FAssetRegistryState> PreviousState = MakeUnique<FAssetRegistryState>();
	if (!PreviousState->Load(*Reader))
	{
		UE_LOGFMT(LogCook, Display, "Cook invalidated for platform {Platform} because the previous AssetRegistry is not available. "
			"Error during reading '{AssetRegistryFile}'. Clearing previously cooked packages.",
			*TargetPlatform->PlatformName(), *PreviousAssetRegistryFile);
		Context.RequestFullRecook(true);
		return false;
	}

	PreviousAssetRegistries.Add(TargetPlatform, MoveTemp(PreviousState));
	return true;
}

TUniquePtr<FAssetRegistryState> FGlobalCookArtifact::DetachAssetRegistry(const ITargetPlatform* TargetPlatform)
{
	TUniquePtr<FAssetRegistryState> Result;
	PreviousAssetRegistries.RemoveAndCopyValue(TargetPlatform, Result);
	return Result;
}

void FGlobalCookArtifact::UpdateOplogPackages(Artifact::FUpdateOplogPackagesContext& Context)
{
	const ITargetPlatform* TargetPlatform = Context.GetTargetPlatform();
	FPlatformData* PlatformData = Cooker.PlatformManager->GetPlatformData(TargetPlatform);
	check(PlatformData && PlatformData->RegistryGenerator);
	FAssetRegistryGenerator& Generator = *PlatformData->RegistryGenerator;

	Generator.RemoveStalePackages(Context.GetOplogPackages());
	Generator.AddGlobalsToCookedAssetRegistry(Cooker);
}

void FGlobalCookArtifact::StoreDataInOplog(Artifact::FStoreDataInOplogContext& Context)
{
	if (!Cooker.CookByTheBookOptions)
	{
		return;
	}
	const TSet<FName>& StartupPackages = Cooker.CookByTheBookOptions->StartupPackages;
	if (StartupPackages.IsEmpty())
	{
		return;
	}

	// The set's iteration order depends on the order packages were loaded at startup, so write the array sorted to keep
	// the op identical between cooks; readers load the array into a set.
	TArray<FName> SortedStartupPackages = StartupPackages.Array();
	Algo::Sort(SortedStartupPackages, FNameLexicalLess());

	FCbWriter Writer;
	Writer.BeginObject();
	Writer.BeginArray("StartupPackages");
	for (FName PackageName : SortedStartupPackages)
	{
		Writer << PackageName;
	}
	Writer.EndArray();
	Writer.EndObject();
	Context.AppendOp(TEXT("Cook.StartupPackages"), Writer.Save().AsObject());
}
void FGlobalCookArtifact::AppendPackageMetadata(Artifact::FAppendPackageMetaDataContext& Context)
{
	if (!Context.Package)
	{
		return;
	}

	static const FName MetadataKey = TEXT("meta.cook.package");

	FCbWriter Writer;
	Writer.BeginObject();

	Writer << "packagesavedhash" << Context.Package->GetSavedHash();

	if (UObject* Asset = Context.Package->FindAssetInPackage())
	{
		FString ClassPath;
		if (UClass* AssetAsClass = Cast<UClass>(Asset))
		{
			// Blueprint/cooked case: the asset is the generated class itself
			ClassPath = AssetAsClass->GetClassPathName().ToString();   // -> /Game/Foo.Foo_C
		}
		else if (Asset->GetClass())
		{
			ClassPath = UE::CookedScriptPathAliases::GetCookedPath(Asset->GetClass()->GetClassPathName()).ToString();
		}
		if (!ClassPath.IsEmpty())
		{
			Writer << "class" << ClassPath;
		}
		static UClass* const PrimaryDataAssetClass = FindObject<UClass>(nullptr, TEXT("/Script/CoreUObject.PrimaryDataAsset"));
		if (Asset->IsA(PrimaryDataAssetClass))
		{
			Writer << "isprimaryasset" << true;
		}
	}
	Writer.EndObject();
	Context.SetAttachment(MetadataKey, Writer.Save().AsObject(), Artifact::Inline);
}

void FCookDirector::ClearCookInProgressFlagFromGlobalCookSettings(const ITargetPlatform* TargetPlatform) const
{
	UE::ConfigAccessTracking::FIgnoreScope IgnoreScope;
	FConfigFile ConfigFile;
	check(GlobalArtifact);
	FString ArtifactName = GlobalArtifact->GetArtifactName();
	FString Filename = GetCookSettingsFileName(TargetPlatform, ArtifactName);
	ConfigFile.Read(Filename);
	ConfigFile.RemoveKeyFromSection(TEXT_CookSettings, TEXT_CookInProgress);
	SaveCookSettings(ConfigFile, TargetPlatform, ArtifactName);
}

} // namespace UE::Cook
