// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "UserGeneratedContentLocalization.h"

#include "Async/ParallelFor.h"
#include "Interfaces/IPluginManager.h"
#include "Internationalization/CultureFilter.h"
#include "Internationalization/TextLocalizationManager.h"
#include "Internationalization/TextLocalizationResource.h"
#include "JsonObjectConverter.h"
#include "LocalizationDelegates.h"
#include "LocTextHelper.h"
#include "Misc/FileHelper.h"
#include "Misc/Paths.h"
#include "PortableObjectFormatDOM.h"
#include "TextLocalizationResourceGenerator.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(UserGeneratedContentLocalization)

DEFINE_LOG_CATEGORY_STATIC(LogUGCLocalization, Log, All);

void FUserGeneratedContentLocalizationDescriptor::InitializeFromProject(const ELocalizedTextSourceCategory LocalizationCategory)
{
	ELocalizationLoadFlags LoadFlags = ELocalizationLoadFlags::None;
	switch (LocalizationCategory)
	{
	case ELocalizedTextSourceCategory::Game:
		LoadFlags |= ELocalizationLoadFlags::Game;
		break;

	case ELocalizedTextSourceCategory::Engine:
		LoadFlags |= ELocalizationLoadFlags::Engine;
		break;

	case ELocalizedTextSourceCategory::Editor:
		LoadFlags |= ELocalizationLoadFlags::Editor;
		break;

	default:
		checkf(false, TEXT("Unexpected ELocalizedTextSourceCategory!"));
		break;
	}

	NativeCulture = FTextLocalizationManager::Get().GetNativeCultureName(LocalizationCategory);
	if (NativeCulture.IsEmpty())
	{
		NativeCulture = TEXT("en");
	}
	CulturesToGenerate = FTextLocalizationManager::Get().GetLocalizedCultureNames(LoadFlags);

	// Filter any cultures that are disabled in shipping or via UGC loc settings
	{
		const FCultureFilter CultureFilter(EBuildConfiguration::Shipping, ELocalizationLoadFlags::Engine | LoadFlags);
		CulturesToGenerate.RemoveAll([&CultureFilter](const FString& Culture)
		{
			return !CultureFilter.IsCultureAllowed(Culture)
				|| GetDefault<UUserGeneratedContentLocalizationSettings>()->CulturesToDisable.Contains(Culture);
		});
	}
}

bool FUserGeneratedContentLocalizationDescriptor::Validate(const FUserGeneratedContentLocalizationDescriptor& DefaultDescriptor)
{
	int32 NumCulturesFixed = 0;

	if (!DefaultDescriptor.CulturesToGenerate.Contains(NativeCulture))
	{
		++NumCulturesFixed;
		NativeCulture = DefaultDescriptor.NativeCulture;
	}

	NumCulturesFixed += CulturesToGenerate.RemoveAll([&DefaultDescriptor](const FString& Culture)
	{
		return !DefaultDescriptor.CulturesToGenerate.Contains(Culture);
	});

	return NumCulturesFixed == 0;
}

bool FUserGeneratedContentLocalizationDescriptor::ToJsonObject(TSharedPtr<FJsonObject>& OutJsonObject) const
{
	OutJsonObject = FJsonObjectConverter::UStructToJsonObject(*this);
	return OutJsonObject.IsValid();
}

bool FUserGeneratedContentLocalizationDescriptor::ToJsonString(FString& OutJsonString) const
{
	return FJsonObjectConverter::UStructToJsonObjectString(*this, OutJsonString);
}

bool FUserGeneratedContentLocalizationDescriptor::ToJsonFile(const TCHAR* InFilename) const
{
	FString UGCLocDescData;
	return ToJsonString(UGCLocDescData) 
		&& FFileHelper::SaveStringToFile(UGCLocDescData, InFilename, FFileHelper::EEncodingOptions::ForceUTF8);
}

bool FUserGeneratedContentLocalizationDescriptor::FromJsonObject(TSharedRef<const FJsonObject> InJsonObject)
{
	return FJsonObjectConverter::JsonObjectToUStruct(ConstCastSharedRef<FJsonObject>(InJsonObject), this);
}

bool FUserGeneratedContentLocalizationDescriptor::FromJsonString(const FString& InJsonString)
{
	return FJsonObjectConverter::JsonObjectStringToUStruct(InJsonString, this);
}

bool FUserGeneratedContentLocalizationDescriptor::FromJsonFile(const TCHAR* InFilename)
{
	FString UGCLocDescData;
	return FFileHelper::LoadFileToString(UGCLocDescData, InFilename)
		&& FromJsonString(UGCLocDescData);
}

namespace UserGeneratedContentLocalization
{

FStringView GetLocalizationTargetNameFieldName()
{
	return TEXTVIEW("UGCLocalizationTargetName");
}

FString GetLocalizationTargetName(const TSharedRef<IPlugin>& Plugin)
{
	FString LocalizationTargetName;

#if WITH_EDITOR
	if (const TSharedPtr<FJsonObject>& CachedDescriptorJson = Plugin->GetDescriptorJson())
	{
		CachedDescriptorJson->TryGetStringField(GetLocalizationTargetNameFieldName(), LocalizationTargetName);
	}
	else
#endif // WITH_EDITOR
	{
		FString FileContents;
		if (FFileHelper::LoadFileToString(FileContents, *Plugin->GetDescriptorFileName()))
		{
			TSharedRef<TJsonReader<>> Reader = TJsonReaderFactory<>::Create(FileContents);
			TSharedPtr<FJsonObject> DescriptorJson;
			if (FJsonSerializer::Deserialize(Reader, DescriptorJson) && DescriptorJson.IsValid())
			{
				DescriptorJson->TryGetStringField(GetLocalizationTargetNameFieldName(), LocalizationTargetName);
			}
		}
	}

	if (!LocalizationTargetName.IsEmpty())
	{
		return LocalizationTargetName;
	}

	// Note: If you change this naming scheme you'll need to handle backwards computability with existing data
	return Plugin->GetName();
}

FString GetLocalizationTargetDirectory(const TSharedRef<IPlugin>& Plugin)
{
	return GetLocalizationTargetDirectory(GetLocalizationTargetName(Plugin), Plugin->GetContentDir());
}

FString GetLocalizationTargetDirectory(const TSharedRef<IPlugin>& Plugin, const FString& LocalizationTargetRootDirectoryOverride)
{
	return GetLocalizationTargetDirectory(GetLocalizationTargetName(Plugin), Plugin->GetContentDir(), LocalizationTargetRootDirectoryOverride);
}

FString GetLocalizationTargetDirectory(const FString& LocalizationTargetName, const FString& PluginContentDirectory)
{
	return FPaths::Combine(PluginContentDirectory, TEXT("Localization"), LocalizationTargetName);
}

FString GetLocalizationTargetDirectory(const FString& LocalizationTargetName, const FString& PluginContentDirectory, const FString& LocalizationTargetRootDirectoryOverride)
{
	return LocalizationTargetRootDirectoryOverride.IsEmpty()
		? GetLocalizationTargetDirectory(LocalizationTargetName, PluginContentDirectory)
		: FPaths::Combine(LocalizationTargetRootDirectoryOverride, LocalizationTargetName);
}

FString GetLocalizationTargetUGCLocFile(const FString& LocalizationTargetName, const FString& LocalizationTargetDirectory)
{
	return FPaths::Combine(LocalizationTargetDirectory, LocalizationTargetName + TEXT(".ugcloc"));
}

FString GetLocalizationTargetPOFile(const FString& LocalizationTargetName, const FString& LocalizationTargetDirectory, const FString& Culture)
{
	return FPaths::Combine(LocalizationTargetDirectory, Culture, LocalizationTargetName + TEXT(".po"));
}

bool CompileLocalizationTarget(const FString& LocalizationTargetDirectory, const FLocTextHelper& LocTextHelper)
{
	const FString LocMetaName = FString::Printf(TEXT("%s.locmeta"), *LocTextHelper.GetTargetName());
	const FString LocResName = FString::Printf(TEXT("%s.locres"), *LocTextHelper.GetTargetName());

	// Generate the LocMeta file
	{
		FTextLocalizationMetaDataResource LocMeta;
		if (FTextLocalizationResourceGenerator::GenerateLocMeta(LocTextHelper, LocResName, LocMeta))
		{
			LocMeta.bIsUGC = true;
			if (!LocMeta.SaveToFile(LocalizationTargetDirectory / LocMetaName))
			{
				UE_LOGF(LogUGCLocalization, Error, "Failed to save LocMeta file for '%ls'", *LocTextHelper.GetTargetName());
				return false;
			}
		}
		else
		{
			UE_LOGF(LogUGCLocalization, Error, "Failed to generate LocMeta file for '%ls'", *LocTextHelper.GetTargetName());
			return false;
		}
	}

	{
		std::atomic<bool> bAnySaveFailed{false};
		
		const TArray<FString>& AllCultures = LocTextHelper.GetAllCultures();
		const int32 NumCultures = AllCultures.Num();
		ParallelFor (NumCultures, [&bAnySaveFailed, &AllCultures, &LocTextHelper, &LocalizationTargetDirectory, &LocResName](const int32 Index)
			{
				if (bAnySaveFailed.load(std::memory_order_relaxed))
				{
					return;
				}
				
				const FString& CultureToGenerate = AllCultures[Index];
				
				FTextLocalizationResource LocRes;
				TMap<FName, TSharedRef<FTextLocalizationResource>> PerPlatformLocRes;
				if (FTextLocalizationResourceGenerator::GenerateLocRes(LocTextHelper, CultureToGenerate, EGenerateLocResFlags::None, LocalizationTargetDirectory / CultureToGenerate / LocResName, LocRes, PerPlatformLocRes))
				{
					checkf(PerPlatformLocRes.Num() == 0, TEXT("UGC localization does not support per-platform LocRes!"));
		
					if (!LocRes.SaveToFile(LocalizationTargetDirectory / CultureToGenerate / LocResName))
					{
						UE_LOGF(LogUGCLocalization, Error, "Failed to save LocRes file for '%ls' (culture '%ls')", *LocTextHelper.GetTargetName(), *CultureToGenerate);
						bAnySaveFailed.store(true, std::memory_order_relaxed);
						return;
					}
				}
				else
				{
					UE_LOGF(LogUGCLocalization, Error, "Failed to generate LocRes file for '%ls' (culture '%ls')", *LocTextHelper.GetTargetName(), *CultureToGenerate);
					bAnySaveFailed.store(true, std::memory_order_relaxed);
					return;
				}
			});
		
		if (bAnySaveFailed.load(std::memory_order_relaxed))
		{
			return false;
		}
	}

	LocalizationDelegates::OnLocalizationTargetDataUpdated.Broadcast(LocalizationTargetDirectory);

	return true;
}

bool CompileLocalization(TArrayView<const TSharedRef<IPlugin>> Plugins, const FUserGeneratedContentLocalizationDescriptor* DefaultDescriptor)
{
	// Localization data is stored per-plugin
	for (const TSharedRef<IPlugin>& Plugin : Plugins)
	{
		const FString PluginLocalizationTargetName = GetLocalizationTargetName(Plugin);
		const FString PluginLocalizationTargetDirectory = GetLocalizationTargetDirectory(PluginLocalizationTargetName, Plugin->GetContentDir());
		if (!CompileLocalization(PluginLocalizationTargetName, PluginLocalizationTargetDirectory, PluginLocalizationTargetDirectory, DefaultDescriptor))
		{
			return false;
		}
	}

	return true;
}

bool CompileLocalization(const FString& LocalizationTargetName, const FString& LocalizationTargetInputDirectory, const FString& LocalizationTargetOutputDirectory, const FUserGeneratedContentLocalizationDescriptor* DefaultDescriptor)
{
	// Load the localization data so that we can compile it
	TSharedPtr<FLocTextHelper> LocTextHelper;
	const ELoadLocalizationResult LoadResult = LoadLocalization(LocalizationTargetName, LocalizationTargetInputDirectory, LocTextHelper, DefaultDescriptor);
	if (LoadResult == ELoadLocalizationResult::NoData)
	{
		// Nothing to do
		return true;
	}
	if (LoadResult == ELoadLocalizationResult::Failed)
	{
		// Failed to load, so can't compile
		return false;
	}
	check(LoadResult == ELoadLocalizationResult::Success);

	return CompileLocalizationTarget(LocalizationTargetOutputDirectory, *LocTextHelper);
}

bool ImportPortableObject(const FString& LocalizationTargetDirectory, const FString& CultureToLoad, const EPortableObjectFormat PoFormat, FLocTextHelper& LocTextHelper)
{
	const bool bIsNativeCulture = CultureToLoad == LocTextHelper.GetNativeCulture();

	const FString POFilename = GetLocalizationTargetPOFile(LocTextHelper.GetTargetName(), LocalizationTargetDirectory, CultureToLoad);

	FString POFileData;
	FPortableObjectFormatDOM POFile;
	if (!FFileHelper::LoadFileToString(POFileData, *POFilename) || !POFile.FromString(POFileData))
	{
		return false;
	}

	// Process each PO entry
	for (auto EntryPairIter = POFile.GetEntriesIterator(); EntryPairIter; ++EntryPairIter)
	{
		const TSharedPtr<FPortableObjectEntry>& POEntry = EntryPairIter->Value;
		if (POEntry->MsgId.IsEmpty() || POEntry->MsgStr.Num() == 0 || POEntry->MsgStr[0].IsEmpty())
		{
			// We ignore the header entry or entries with no translation.
			continue;
		}

		FString Namespace;
		FString Key;
		FString SourceText;
		FString Translation;
		PortableObjectPipeline::ParseBasicPOFileEntry(*POEntry, Namespace, Key, SourceText, Translation, ELocalizedTextCollapseMode::IdenticalTextIdAndSource, PoFormat);

		// Unkeyed entries are rejected by the manifest and archives, and could never be looked up at runtime
		if (Key.IsEmpty())
		{
			UE_LOGF(LogUGCLocalization, Warning, "Skipping PO entry without a key in '%ls' (msgctxt '%ls', msgid '%ls')", *POFilename, *POEntry->MsgCtxt, *POEntry->MsgId);
			continue;
		}

		// PO files don't contain the key meta-data so we can't reconstruct this
		// Key meta-data only exists to force the PO file export an ID that contains both the namespace AND key though, so it doesn't matter if it's lost here as it won't affect the LocRes generation
		TSharedPtr<FLocMetadataObject> KeyMetadataObj = nullptr;

		// Not all formats contain the source string, so if the source is empty then 
		// we'll assume the translation was made against the most up-to-date source
		if (SourceText.IsEmpty())
		{
			if (bIsNativeCulture)
			{
				SourceText = Translation;
			}
			else if (const TSharedPtr<FArchiveEntry> NativeEntry = LocTextHelper.FindTranslation(LocTextHelper.GetNativeCulture(), Namespace, Key, KeyMetadataObj))
			{
				SourceText = NativeEntry->Translation.Text;
			}
		}

		// If this is the native culture then we also add it as source in the manifest
		if (bIsNativeCulture)
		{
			FManifestContext ManifestContext;
			ManifestContext.SourceLocation = POEntry->ReferenceComments.Num() > 0 ? POEntry->ReferenceComments[0] : FString();
			ManifestContext.Key = Key;
			ManifestContext.KeyMetadataObj = KeyMetadataObj;
			LocTextHelper.AddSourceText(Namespace, FLocItem(SourceText), ManifestContext);
		}

		// All cultures add this info as a translation
		LocTextHelper.AddTranslation(CultureToLoad, Namespace, Key, KeyMetadataObj, FLocItem(SourceText), FLocItem(Translation), /*bIsOptional*/false);
	}

	return true;
}

ELoadLocalizationResult LoadLocalization(const FString& LocalizationTargetName, const FString& LocalizationTargetDirectory, TSharedPtr<FLocTextHelper>& OutLocTextHelper, const FUserGeneratedContentLocalizationDescriptor* DefaultDescriptor)
{
	const FString UGCLocFilename = GetLocalizationTargetUGCLocFile(LocalizationTargetName, LocalizationTargetDirectory);
	if (!FPaths::FileExists(UGCLocFilename))
	{
		// Nothing to do
		return ELoadLocalizationResult::NoData;
	}

	// Read the UGC localization descriptor settings that were used to generate this localization data
	FUserGeneratedContentLocalizationDescriptor UGCLocDescriptor;
	if (!UGCLocDescriptor.FromJsonFile(*UGCLocFilename))
	{
		UE_LOGF(LogUGCLocalization, Error, "Failed to load localization descriptor for '%ls'", *LocalizationTargetName);
		return ELoadLocalizationResult::Failed;
	}

	// Validate the loaded settings against the given default
	// This will remove/reset any invalid data
	if (DefaultDescriptor)
	{
		UGCLocDescriptor.Validate(*DefaultDescriptor);
	}

	// Create in-memory versions of the manifest/archives that we will populate below
	OutLocTextHelper = MakeShared<FLocTextHelper>(LocalizationTargetDirectory, FString::Printf(TEXT("%s.manifest"), *LocalizationTargetName), FString::Printf(TEXT("%s.archive"), *LocalizationTargetName), UGCLocDescriptor.NativeCulture, UGCLocDescriptor.CulturesToGenerate, nullptr);
	OutLocTextHelper->LoadAll(ELocTextHelperLoadFlags::Create);

	// Do we actually have any PO files to load?
	// If we don't then consider this to be a NoData result (rather than error), as the user likely deleted the PO files but left the UGC localization descriptor
	
	const TArray<FString>& AllCultures = OutLocTextHelper->GetAllCultures();
	{
		bool bHasPOFiles = false;
		for (const FString& CultureToGenerate : AllCultures)
		{
			if (const FString POFilename = GetLocalizationTargetPOFile(OutLocTextHelper->GetTargetName(), LocalizationTargetDirectory, CultureToGenerate);
				FPaths::FileExists(POFilename))
			{
				bHasPOFiles = true;
				break;
			}
		}
		if (!bHasPOFiles)
		{
			return ELoadLocalizationResult::NoData;
		}
	}
	
	const FString NativeCulture = OutLocTextHelper->GetNativeCulture();
	
	// If the native PO file is missing then we effectively have no localization data, but consider that case a warning
	if (const FString POFilename = GetLocalizationTargetPOFile(OutLocTextHelper->GetTargetName(), LocalizationTargetDirectory, NativeCulture);
		!FPaths::FileExists(POFilename))
	{
		UE_LOGF(LogUGCLocalization, Warning, "Missing PO file for '%ls' (culture '%ls')", *OutLocTextHelper->GetTargetName(), *NativeCulture);
		return ELoadLocalizationResult::NoData;
	}

	// Import each PO file data, as we'll use it to generate the LocRes (via FLocTextHelper)
	// We always process the native culture first as it's also used to populate the manifest with the source texts
	if (!ImportPortableObject(LocalizationTargetDirectory, OutLocTextHelper->GetNativeCulture(), UGCLocDescriptor.PoFormat, *OutLocTextHelper))
	{
		UE_LOGF(LogUGCLocalization, Error, "Failed to load PO file for '%ls' (culture '%ls')", *OutLocTextHelper->GetTargetName(), *NativeCulture);
		return ELoadLocalizationResult::Failed;
	}
	
	{
		std::atomic<bool> bAnyImportFailed{false};
		const FString& OutLocTargetName = OutLocTextHelper->GetTargetName();
		ParallelFor(AllCultures.Num(), [&bAnyImportFailed, &AllCultures, &NativeCulture, &OutLocTargetName, &OutLocTextHelper, &LocalizationTargetDirectory, &UGCLocDescriptor](const int32 Index)
			{	
				// this is a simple early-out flag so 'relaxed' is sufficient
				if (bAnyImportFailed.load(std::memory_order_relaxed))
				{
					return;
				}
				
				const FString& Culture = AllCultures[Index];
				if (Culture == NativeCulture)
				{
					return;
				}
				
				// Quick existence check (fast)
				const FString POFilename = GetLocalizationTargetPOFile(OutLocTargetName, LocalizationTargetDirectory, Culture);
				if (!FPaths::FileExists(POFilename))
				{
					UE_LOGF(LogUGCLocalization, Warning, "Missing PO file for '%ls' (culture '%ls')", *OutLocTargetName, *Culture);
					return;
				}
				
				if (!ImportPortableObject(LocalizationTargetDirectory, Culture, UGCLocDescriptor.PoFormat, *OutLocTextHelper))
				{
					UE_LOGF(LogUGCLocalization, Error, "Failed to load PO file for '%ls' (culture '%ls')", *OutLocTargetName, *Culture);
					bAnyImportFailed.store(true, std::memory_order_relaxed);
				}
			});
		
		if (bAnyImportFailed.load(std::memory_order_relaxed))
		{
			return ELoadLocalizationResult::Failed;
		}
	}
	return ELoadLocalizationResult::Success;
}

}
