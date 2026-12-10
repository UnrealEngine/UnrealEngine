// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "GatherTextLocRecord.h"

#include "Algo/AllOf.h"
#include "Algo/Sort.h"
#include "Internationalization/InternationalizationManifest.h"
#include "Internationalization/InternationalizationMetadata.h"
#include "JsonUtils/RapidJsonUtils.h"
#include "LocTextHelper.h"
#include "LocalizationFileUtil.h"
#include "Misc/Char.h"
#include "Misc/FileHelper.h"
#include "Misc/PackageName.h"
#include "Misc/Paths.h"
#include "Serialization/JsonInternationalizationMetadataSerializer.h"

namespace UE::GatherText
{
	namespace LocRecord
	{
		/**
		 * Format version of the localization record file; bump it when changing what an existing section means, which readers of this version
		 * can't handle (a new section doesn't need it, as readers skip the sections they don't know)
		 */
		constexpr int32 FormatVersion = 1;

		/** Fields of the localization record file, and of its Sites section */
		constexpr const TCHAR* FormatVersionField = TEXT("FormatVersion");
		constexpr const TCHAR* SitesField = TEXT("Sites");
		constexpr const TCHAR* PackagesField = TEXT("Packages");
		constexpr const TCHAR* FilesField = TEXT("Files");
		constexpr const TCHAR* PathField = TEXT("Path");
		constexpr const TCHAR* ExternalPathField = TEXT("ExternalPath");
		constexpr const TCHAR* ObjectPathField = TEXT("ObjectPath");
		constexpr const TCHAR* UnresolvedField = TEXT("Unresolved");
		constexpr const TCHAR* TextIdsField = TEXT("TextIds");
		constexpr const TCHAR* NamespaceField = TEXT("Namespace");
		constexpr const TCHAR* KeyField = TEXT("Key");
		constexpr const TCHAR* KeyMetadataField = TEXT("KeyMetadata");

		/** The order the Sites are written in: Sites by path then external path, and texts by namespace, key then key metadata */
		static int32 ComparePaths(const FString& InA, const FString& InB)
		{
			// Sites compare case-insensitively, so no two Sites differ only by case, and a case-sensitive comparison orders them deterministically
			return InA.Compare(InB, ESearchCase::CaseSensitive);
		}

		static bool SiteLess(const FTextSite* InA, const FTextSite* InB)
		{
			if (const int32 Comparison = ComparePaths(InA->Path, InB->Path))
			{
				return Comparison < 0;
			}
			if (const int32 Comparison = ComparePaths(InA->ExternalPath, InB->ExternalPath))
			{
				return Comparison < 0;
			}
			return InA->Type < InB->Type;
		}

		static bool TextIdLess(const FManifestTextId* InA, const FManifestTextId* InB)
		{
			if (const int32 Comparison = InA->Namespace.GetString().Compare(InB->Namespace.GetString(), ESearchCase::CaseSensitive))
			{
				return Comparison < 0;
			}
			if (const int32 Comparison = InA->Key.GetString().Compare(InB->Key.GetString(), ESearchCase::CaseSensitive))
			{
				return Comparison < 0;
			}
			if (InA->KeyMetadata.IsValid() != InB->KeyMetadata.IsValid())
			{
				return !InA->KeyMetadata.IsValid();
			}
			return InA->KeyMetadata.IsValid()
				&& FJsonInternationalizationMetaDataSerializer::MetadataToString(InA->KeyMetadata) < FJsonInternationalizationMetaDataSerializer::MetadataToString(InB->KeyMetadata);
		}

		static Json::FValue WriteTextIds(const TSet<FManifestTextId>& InTextIds, Json::FAllocator& InAllocator)
		{
			TArray<const FManifestTextId*> SortedTextIds;
			SortedTextIds.Reserve(InTextIds.Num());
			for (const FManifestTextId& TextId : InTextIds)
			{
				SortedTextIds.Add(&TextId);
			}
			Algo::Sort(SortedTextIds, &TextIdLess);

			Json::FValue TextIdsValue(rapidjson::kArrayType);
			TextIdsValue.Reserve(SortedTextIds.Num(), InAllocator);
			for (const FManifestTextId* TextId : SortedTextIds)
			{
				Json::FValue TextIdValue(rapidjson::kObjectType);
				TextIdValue.AddMember(Json::MakeStringRef(NamespaceField), Json::MakeStringValue(TextId->Namespace.GetString(), InAllocator), InAllocator);
				TextIdValue.AddMember(Json::MakeStringRef(KeyField), Json::MakeStringValue(TextId->Key.GetString(), InAllocator), InAllocator);
				if (TextId->KeyMetadata)
				{
					Json::FValue KeyMetadataValue(rapidjson::kObjectType);
					FJsonInternationalizationMetaDataSerializer::SerializeMetadata(TextId->KeyMetadata.ToSharedRef(), KeyMetadataValue, InAllocator);
					if (KeyMetadataValue.MemberCount() > 0)
					{
						TextIdValue.AddMember(Json::MakeStringRef(KeyMetadataField), MoveTemp(KeyMetadataValue), InAllocator);
					}
				}
				TextIdsValue.PushBack(MoveTemp(TextIdValue), InAllocator);
			}
			return TextIdsValue;
		}

		static bool ReadTextIds(Json::FConstObject InSiteObject, TSet<FManifestTextId>& OutTextIds)
		{
			const TOptional<Json::FConstArray> TextIdsArray = Json::GetArrayField(InSiteObject, TextIdsField);
			if (!TextIdsArray)
			{
				return false;
			}

			OutTextIds.Reserve(TextIdsArray->Size());
			for (const Json::FValue& TextIdValue : *TextIdsArray)
			{
				if (!TextIdValue.IsObject())
				{
					return false;
				}
				const Json::FConstObject TextIdObject = TextIdValue.GetObject();
				const TOptional<FStringView> Namespace = Json::GetStringField(TextIdObject, NamespaceField);
				const TOptional<FStringView> Key = Json::GetStringField(TextIdObject, KeyField);
				if (!Namespace || !Key)
				{
					return false;
				}

				FManifestTextId TextId;
				TextId.Namespace = FString(*Namespace);
				TextId.Key = FString(*Key);
				if (const TOptional<Json::FConstObject> KeyMetadataObject = Json::GetObjectField(TextIdObject, KeyMetadataField))
				{
					FJsonInternationalizationMetaDataSerializer::DeserializeMetadata(*KeyMetadataObject, TextId.KeyMetadata);
				}
				OutTextIds.Add(MoveTemp(TextId));
			}
			return true;
		}
	}

	FManifestTextId::FManifestTextId(const FLocKey& InNamespace, const FManifestContext& InContext)
		: Namespace(InNamespace)
		, Key(InContext.Key)
		, KeyMetadata(InContext.KeyMetadataObj)
	{
	}

	bool FManifestTextId::operator==(const FManifestTextId& InOther) const
	{
		if (Namespace != InOther.Namespace || Key != InOther.Key || KeyMetadata.IsValid() != InOther.KeyMetadata.IsValid())
		{
			return false;
		}
		// The metadata objects are either both null, or both valid (as FManifestEntry::FindContext compares them)
		return !KeyMetadata.IsValid() || *KeyMetadata == *InOther.KeyMetadata;
	}

	bool GetSourceLocationSite(const FString& InSourceLocation, FTextSite& OutSite)
	{
		OutSite = FTextSite();

		if (InSourceLocation.IsEmpty())
		{
			return false;
		}

		// The asset step writes object paths, which start with the long package name (eg, /Mount/Path/Package.Object:SubObject.Property)
		if (InSourceLocation[0] == TEXT('/'))
		{
			// The package name ends at the first '.', so this also ignores what follows the object path (eg, " [Script Bytecode]")
			const FStringView PackageName = FPackageName::ObjectPathToPackageName(FStringView(InSourceLocation));
			if (!FPackageName::IsValidLongPackageName(PackageName, /*bIncludeReadOnlyRoots*/true))
			{
				return false;
			}
			OutSite.Type = FTextSite::EType::Package;
			OutSite.Path = FString(PackageName);
			return true;
		}

		// The source and Verse steps write file paths relative to their base path, followed by the location of the text: a line number (eg,
		// File.cpp(42)), or a range of numbers separated by commas (eg, File.verse(12,5,12,30), as Verse writes them); a path that ends with
		// other text in parentheses has no location
		const FStringView SourceLocation(InSourceLocation);
		int32 LocationStart = INDEX_NONE;
		if (SourceLocation.EndsWith(TEXT(')')) && SourceLocation.FindLastChar(TEXT('('), LocationStart))
		{
			const FStringView Location = SourceLocation.Mid(LocationStart + 1, SourceLocation.Len() - LocationStart - 2);
			if (!Location.IsEmpty() && FChar::IsDigit(Location[0]) && Algo::AllOf(Location, [](const TCHAR InChar) { return FChar::IsDigit(InChar) || InChar == TEXT(','); }))
			{
				OutSite.Type = FTextSite::EType::File;
				OutSite.Path = FString(SourceLocation.Left(LocationStart));
				return true;
			}
		}

		// A file path without a location may not be relative to the base path (eg, the source step writes the file of a string table imported
		// from a file relative to a content directory, which one isn't recorded)
		OutSite.Type = FTextSite::EType::UnresolvedFile;
		OutSite.Path = InSourceLocation;
		return true;
	}

	FString MakeSiteFilePath(const FString& InFilename, const FString& InSourceBasePath)
	{
		FString SitePath = InFilename;
		FPaths::MakePathRelativeTo(SitePath, *InSourceBasePath);
		return SitePath;
	}

	FString ResolveSiteFilePath(const FString& InSitePath, const FString& InSourceBasePath)
	{
		// The gather steps make their paths relative with FPaths::MakePathRelativeTo, which is relative to the directory of the base path: the
		// base path itself if it ends with a separator (eg, the project directory), otherwise its parent (eg, a plugin's base directory)
		FString Filename = FPaths::IsRelative(InSitePath) ? FPaths::GetPath(FPaths::ConvertRelativePathToFull(InSourceBasePath)) / InSitePath : InSitePath;
		Filename = FPaths::ConvertRelativePathToFull(MoveTemp(Filename));
		FPaths::NormalizeFilename(Filename);
		return Filename;
	}

	FString GetLocRecordPath(const FString& InDestinationPath, const FString& InManifestName)
	{
		return FPaths::ConvertRelativePathToFull(InDestinationPath) / (FPaths::GetBaseFilename(InManifestName) + TEXT(".locrecord"));
	}

	void FTextSites::Add(const FTextSite& InSite, const FManifestTextId& InTextId)
	{
		Sites.FindOrAdd(InSite).Add(InTextId);
	}

	void FTextSites::Append(const FTextSite& InSite, const TSet<FManifestTextId>& InTextIds)
	{
		Sites.FindOrAdd(InSite).Append(InTextIds);
	}

	bool FTextSites::AddFromSourceLocation(const FLocKey& InNamespace, const FManifestContext& InContext)
	{
		FTextSite Site;
		if (!GetSourceLocationSite(InContext.SourceLocation, Site))
		{
			return false;
		}
		Add(Site, FManifestTextId(InNamespace, InContext));
		return true;
	}

	void FTextSites::KeepManifestTexts(const FLocTextHelper& InManifestHelper)
	{
		TSet<FManifestTextId> ManifestTextIds;
		InManifestHelper.EnumerateSourceTexts([&ManifestTextIds](TSharedRef<FManifestEntry> InEntry)
		{
			for (const FManifestContext& Context : InEntry->Contexts)
			{
				ManifestTextIds.Add(FManifestTextId(InEntry->Namespace, Context));
			}
			return true;
		}, /*InCheckDependencies*/false);

		for (auto SiteIt = Sites.CreateIterator(); SiteIt; ++SiteIt)
		{
			for (auto TextIdIt = SiteIt->Value.CreateIterator(); TextIdIt; ++TextIdIt)
			{
				if (!ManifestTextIds.Contains(*TextIdIt))
				{
					TextIdIt.RemoveCurrent();
				}
			}
			if (SiteIt->Value.IsEmpty())
			{
				SiteIt.RemoveCurrent();
			}
		}
	}

	bool FTextSites::Load(const FString& InLocRecordPath, FString& OutReason)
	{
		Sites.Reset();

		FString LocRecordText;
		if (!FFileHelper::LoadFileToString(LocRecordText, *InLocRecordPath))
		{
			OutReason = FPaths::FileExists(InLocRecordPath)
				? FString::Printf(TEXT("its localization record file '%s' couldn't be read"), *InLocRecordPath)
				: FString::Printf(TEXT("there's no localization record file '%s'"), *InLocRecordPath);
			return false;
		}

		TValueOrError<Json::FDocument, Json::FParseError> LocRecordDocument = Json::Parse(LocRecordText);
		TOptional<Json::FConstObject> LocRecordObject = LocRecordDocument.HasValue() ? Json::GetRootObject(LocRecordDocument.GetValue()) : TOptional<Json::FConstObject>();
		if (!LocRecordObject)
		{
			OutReason = FString::Printf(TEXT("its localization record file '%s' isn't a valid JSON object"), *InLocRecordPath);
			return false;
		}

		// Any other format version isn't read: a newer one may mean something this reader can't know
		const TOptional<int32> LocRecordFormatVersion = Json::GetInt32Field(*LocRecordObject, LocRecord::FormatVersionField);
		if (!LocRecordFormatVersion || *LocRecordFormatVersion != LocRecord::FormatVersion)
		{
			OutReason = FString::Printf(TEXT("its localization record file '%s' isn't format version %d"), *InLocRecordPath, LocRecord::FormatVersion);
			return false;
		}

		// The Sites are in their own section; the other sections are skipped (eg, from a newer writer of this format version)
		const TOptional<Json::FConstObject> SitesObject = Json::GetObjectField(*LocRecordObject, LocRecord::SitesField);
		if (!SitesObject)
		{
			// No Sites
			return true;
		}

		auto ReadSites = [this, &SitesObject](const TCHAR* InSitesField, const bool bIsPackage) -> bool
		{
			const TOptional<Json::FConstArray> SitesArray = Json::GetArrayField(*SitesObject, InSitesField);
			if (!SitesArray)
			{
				// No Sites of this type
				return true;
			}

			for (const Json::FValue& SiteValue : *SitesArray)
			{
				if (!SiteValue.IsObject())
				{
					return false;
				}
				const Json::FConstObject SiteObject = SiteValue.GetObject();

				const TOptional<FStringView> Path = Json::GetStringField(SiteObject, LocRecord::PathField);
				if (!Path || Path->IsEmpty())
				{
					return false;
				}

				FTextSite Site;
				Site.Path = FString(*Path);
				if (bIsPackage)
				{
					Site.Type = FTextSite::EType::Package;
					if (const TOptional<FStringView> ExternalPath = Json::GetStringField(SiteObject, LocRecord::ExternalPathField))
					{
						Site.ExternalPath = FString(*ExternalPath);
					}
					if (const TOptional<FStringView> ObjectPath = Json::GetStringField(SiteObject, LocRecord::ObjectPathField))
					{
						Site.ObjectPath = FString(*ObjectPath);
					}
				}
				else
				{
					const TOptional<bool> bIsUnresolved = Json::GetBoolField(SiteObject, LocRecord::UnresolvedField);
					Site.Type = bIsUnresolved.Get(false) ? FTextSite::EType::UnresolvedFile : FTextSite::EType::File;
				}

				TSet<FManifestTextId> TextIds;
				if (!LocRecord::ReadTextIds(SiteObject, TextIds))
				{
					return false;
				}
				Append(Site, TextIds);
			}
			return true;
		};

		if (!ReadSites(LocRecord::PackagesField, /*bIsPackage*/true) || !ReadSites(LocRecord::FilesField, /*bIsPackage*/false))
		{
			Sites.Reset();
			OutReason = FString::Printf(TEXT("its localization record file '%s' has an invalid Site"), *InLocRecordPath);
			return false;
		}
		return true;
	}

	bool FTextSites::Save(const FString& InLocRecordPath, const TSharedPtr<ILocFileNotifies>& InLocFileNotifies) const
	{
		// Sorted rather than in the map's order, so that the same Sites always give the same bytes, and an unchanged file is left alone by
		// WriteFileIfModified (and diffs only show what changed)
		TArray<const FTextSite*> PackageSites;
		TArray<const FTextSite*> FileSites;
		for (const TPair<FTextSite, TSet<FManifestTextId>>& SitePair : Sites)
		{
			if (!SitePair.Value.IsEmpty())
			{
				(SitePair.Key.Type == FTextSite::EType::Package ? PackageSites : FileSites).Add(&SitePair.Key);
			}
		}
		Algo::Sort(PackageSites, &LocRecord::SiteLess);
		Algo::Sort(FileSites, &LocRecord::SiteLess);

		return Localization::FileUtil::WriteFileIfModified(InLocRecordPath,
			[this, &PackageSites, &FileSites](const FString& Filename)
			{
				Json::FDocument LocRecordDocument(rapidjson::kObjectType);
				Json::FAllocator& Allocator = LocRecordDocument.GetAllocator();
				LocRecordDocument.AddMember(Json::MakeStringRef(LocRecord::FormatVersionField), Json::FValue(LocRecord::FormatVersion), Allocator);

				auto WriteSites = [this, &Allocator](const TArray<const FTextSite*>& InSortedSites)
				{
					Json::FValue SitesValue(rapidjson::kArrayType);
					SitesValue.Reserve(InSortedSites.Num(), Allocator);
					for (const FTextSite* Site : InSortedSites)
					{
						Json::FValue SiteValue(rapidjson::kObjectType);
						SiteValue.AddMember(Json::MakeStringRef(LocRecord::PathField), Json::MakeStringValue(Site->Path, Allocator), Allocator);
						if (!Site->ExternalPath.IsEmpty())
						{
							SiteValue.AddMember(Json::MakeStringRef(LocRecord::ExternalPathField), Json::MakeStringValue(Site->ExternalPath, Allocator), Allocator);
						}
						if (!Site->ObjectPath.IsEmpty())
						{
							SiteValue.AddMember(Json::MakeStringRef(LocRecord::ObjectPathField), Json::MakeStringValue(Site->ObjectPath, Allocator), Allocator);
						}
						if (Site->Type == FTextSite::EType::UnresolvedFile)
						{
							SiteValue.AddMember(Json::MakeStringRef(LocRecord::UnresolvedField), Json::FValue(true), Allocator);
						}
						SiteValue.AddMember(Json::MakeStringRef(LocRecord::TextIdsField), LocRecord::WriteTextIds(Sites.FindChecked(*Site), Allocator), Allocator);
						SitesValue.PushBack(MoveTemp(SiteValue), Allocator);
					}
					return SitesValue;
				};

				Json::FValue SitesSectionValue(rapidjson::kObjectType);
				SitesSectionValue.AddMember(Json::MakeStringRef(LocRecord::PackagesField), WriteSites(PackageSites), Allocator);
				SitesSectionValue.AddMember(Json::MakeStringRef(LocRecord::FilesField), WriteSites(FileSites), Allocator);
				LocRecordDocument.AddMember(Json::MakeStringRef(LocRecord::SitesField), MoveTemp(SitesSectionValue), Allocator);
				return FFileHelper::SaveStringToFile(Json::WritePretty(LocRecordDocument), *Filename, FFileHelper::EEncodingOptions::ForceUTF8WithoutBOM);
			}, &Localization::FileUtil::TextHash, InLocFileNotifies);
	}
}
