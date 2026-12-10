// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "DocumentationUrlHelpers.h"

#include "Misc/ConfigCacheIni.h"
#include "Misc/EngineBuildSettings.h"
#include "Misc/EngineVersion.h"

namespace UE::Documentation
{
	bool GetDocumentationURL(const TCHAR* Key, FString& OutURL, const bool bCheckRocket /* = false */)
	{
		check(Key);
		check(GConfig);
		OutURL.Empty();

		bool bFound = false;

		const FString MainUrlSection = TEXT("UnrealEd.URLs");
		const FString OverrideUrlSection = TEXT("UnrealEd.URLOverrides");

		if (!FEngineBuildSettings::IsInternalBuild() && !FEngineBuildSettings::IsPerforceBuild())
		{
			// For external builds try to find in the overrides first.
			bFound = GConfig->GetString(*OverrideUrlSection, Key, OutURL, GEditorIni);
		}

		if (!bFound)
		{
			bFound = GConfig->GetString(*MainUrlSection, Key, OutURL, GEditorIni);
		}

		return bFound;
	}

	void ReplaceDocumentationURLWildcards(FString& Url, const FCultureRef& Culture, const FString& PageId /* = FString() */)
	{
		static FString Version = FString::FromInt(FEngineVersion::Current().GetMajor()) + TEXT(".") + FString::FromInt(FEngineVersion::Current().GetMinor());
		Url.ReplaceInline(TEXT("{VERSION}"), *Version);
		Url.ReplaceInline(TEXT("{I18N}"), *(Culture->GetName()));
		Url.ReplaceInline(TEXT("{PAGEID}"), *PageId);
	}
}
