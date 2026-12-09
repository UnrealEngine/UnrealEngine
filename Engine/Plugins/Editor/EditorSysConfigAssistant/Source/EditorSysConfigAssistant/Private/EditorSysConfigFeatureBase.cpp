// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "EditorSysConfigFeatureBase.h"

#include "Containers/Array.h"
#include "Containers/UnrealString.h"
#include "CoreGlobals.h"
#include "Misc/ConfigCacheIni.h"
#include "Misc/Guid.h"

namespace UE::EditorSysConfigAssistant::Private
{
	static const TCHAR* IgnoredVersionsSection = TEXT("EditorSysConfigAssistant");
	static const TCHAR* IgnoredVersionsKey = TEXT("IgnoredFeatureVersions");

	/**
	 * The ignored version GUIDs, read from GEditorSettingsIni on the first call.
	 * SetVersionIgnored is the only writer, so the read is not repeated per query.
	 */
	static TArray<FString>& GetIgnoredVersions()
	{
		static TArray<FString> SerializedGuids = []()
		{
			TArray<FString> ConfiguredGuids;
			GConfig->GetArray(IgnoredVersionsSection, IgnoredVersionsKey, ConfiguredGuids, GEditorSettingsIni);
			return ConfiguredGuids;
		}();

		return SerializedGuids;
	}

	static bool IsVersionIgnored(const FGuid& Version)
	{
		return GetIgnoredVersions().Contains(Version.ToString(EGuidFormats::DigitsWithHyphens));
	}

	static void SetVersionIgnored(const FGuid& Version, bool bIgnored)
	{
		TArray<FString>& SerializedGuids = GetIgnoredVersions();

		const FString SerializedVersion = Version.ToString(EGuidFormats::DigitsWithHyphens);
		if (bIgnored)
		{
			SerializedGuids.AddUnique(SerializedVersion);
		}
		else
		{
			SerializedGuids.Remove(SerializedVersion);
		}

		GConfig->SetArray(IgnoredVersionsSection, IgnoredVersionsKey, SerializedGuids, GEditorSettingsIni);
		GConfig->Flush(/*bRemoveFromCache*/ false, GEditorSettingsIni);
	}
}

bool FEditorSysConfigFeatureBase::IsFeatureIgnored() const
{
	return SupportsIgnoring() && UE::EditorSysConfigAssistant::Private::IsVersionIgnored(GetVersion());
}

void FEditorSysConfigFeatureBase::IgnoreFeature()
{
	if (SupportsIgnoring())
	{
		UE::EditorSysConfigAssistant::Private::SetVersionIgnored(GetVersion(), true);
		BroadcastOnChanged();
	}
}

void FEditorSysConfigFeatureBase::RestoreIgnoredFeature()
{
	if (SupportsIgnoring())
	{
		UE::EditorSysConfigAssistant::Private::SetVersionIgnored(GetVersion(), false);
		BroadcastOnChanged();
	}
}
