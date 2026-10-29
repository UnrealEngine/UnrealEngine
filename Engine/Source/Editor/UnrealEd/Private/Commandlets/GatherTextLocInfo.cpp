// Copyright Epic Games, Inc. All Rights Reserved.

#include "GatherTextLocInfo.h"

#include "JsonUtils/RapidJsonUtils.h"
#include "LocTextHelper.h"
#include "LocalizationFileUtil.h"
#include "Misc/FileHelper.h"
#include "Misc/Paths.h"

namespace UE::Localization::LocInfo
{
	/** Format version of the localization info file; bump it when making a change that readers of an older version can't handle */
	constexpr int32 FormatVersion = 1;

	/** Fields of the localization info file */
	constexpr const TCHAR* FormatVersionField = TEXT("FormatVersion");
	constexpr const TCHAR* RevisionField = TEXT("Revision");

	FString GetLocInfoPath(const FString& InDestinationPath, const FString& InManifestName)
	{
		return FPaths::ConvertRelativePathToFull(InDestinationPath) / (FPaths::GetBaseFilename(InManifestName) + TEXT(".locinfo"));
	}

	bool WriteLocInfo(const FString& InLocInfoPath, const FString& InGatherRevision, const TSharedPtr<ILocFileNotifies>& InLocFileNotifies)
	{
		return FileUtil::WriteFileIfModified(InLocInfoPath,
			[&InGatherRevision](const FString& Filename)
			{
				Json::FDocument LocInfoDocument(rapidjson::kObjectType);
				Json::FAllocator& Allocator = LocInfoDocument.GetAllocator();
				LocInfoDocument.AddMember(Json::MakeStringRef(FormatVersionField), Json::FValue(FormatVersion), Allocator);
				if (!InGatherRevision.IsEmpty())
				{
					LocInfoDocument.AddMember(Json::MakeStringRef(RevisionField), Json::MakeStringValue(InGatherRevision, Allocator), Allocator);
				}
				return FFileHelper::SaveStringToFile(Json::WritePretty(LocInfoDocument), *Filename, FFileHelper::EEncodingOptions::ForceUTF8WithoutBOM);
			}, &FileUtil::TextHash, InLocFileNotifies);
	}

	bool ReadGatherRevision(const FString& InLocInfoPath, FString& OutGatherRevision, FString& OutReason)
	{
		OutGatherRevision.Reset();

		FString LocInfoText;
		if (!FFileHelper::LoadFileToString(LocInfoText, *InLocInfoPath))
		{
			OutReason = FPaths::FileExists(InLocInfoPath)
				? FString::Printf(TEXT("the localization info file '%s' couldn't be read"), *InLocInfoPath)
				: FString::Printf(TEXT("there's no localization info file '%s'"), *InLocInfoPath);
			return false;
		}

		TValueOrError<Json::FDocument, Json::FParseError> LocInfoDocument = Json::Parse(LocInfoText);
		TOptional<Json::FConstObject> LocInfoObject = LocInfoDocument.HasValue() ? Json::GetRootObject(LocInfoDocument.GetValue()) : TOptional<Json::FConstObject>();
		if (!LocInfoObject)
		{
			OutReason = FString::Printf(TEXT("the localization info file '%s' isn't a valid JSON object"), *InLocInfoPath);
			return false;
		}

		// A reader treats a newer format version as recording no gather revision, as it can't know what changed
		const TOptional<int32> LocInfoFormatVersion = Json::GetInt32Field(*LocInfoObject, FormatVersionField);
		if (!LocInfoFormatVersion || *LocInfoFormatVersion > FormatVersion)
		{
			OutReason = FString::Printf(TEXT("the localization info file '%s' has an unknown format version"), *InLocInfoPath);
			return false;
		}

		// A full gather without a workspace revision clears the gather revision, as the manifest no longer matches it
		const TOptional<FStringView> Revision = Json::GetStringField(*LocInfoObject, RevisionField);
		if (!Revision || Revision->IsEmpty())
		{
			OutReason = FString::Printf(TEXT("the localization info file '%s' records no gather revision"), *InLocInfoPath);
			return false;
		}

		OutGatherRevision = FString(*Revision);
		return true;
	}
}
