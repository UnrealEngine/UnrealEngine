// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "MountInspectorTypes.h"

#if UE_WITH_IODISPATCHER_DEBUG_INFO

#include "Misc/EnumRange.h"
#include "Misc/StringBuilder.h"

const TCHAR* LexToString(EMountInspectorEntryState State)
{
	switch (State)
	{
	case EMountInspectorEntryState::Missing:
		return TEXT("Missing");
	case EMountInspectorEntryState::Unmounted:
		return TEXT("Unmounted");
	case EMountInspectorEntryState::Mounted:
		return TEXT("Mounted");
	case EMountInspectorEntryState::PendingEncryptionKey:
		return TEXT("PendingEncryptionKey");
	case EMountInspectorEntryState::PendingHostGroup:
		return TEXT("PendingHostGroup");
	case EMountInspectorEntryState::MountFailed:
		return TEXT("MountFailed");
	default:
		return TEXT("Unknown");
	}
}

const TCHAR* LexToString(EMountInspectorFileType FileType)
{
	switch (FileType)
	{
	case EMountInspectorFileType::Pak:
		return TEXT("pak");
	case EMountInspectorFileType::Utoc:
		return TEXT("utoc");
	case EMountInspectorFileType::OnDemandToc:
		return TEXT("uondemandtoc");
	case EMountInspectorFileType::EditorOptionalUtoc:
		return TEXT("editorOptional");
	default:
		return TEXT("unknown");
	}
}

const TCHAR* LexToString(EMountInspectorBundleState State)
{
	switch (State)
	{
	case EMountInspectorBundleState::NotInstalled:
		return TEXT("NotInstalled");
	case EMountInspectorBundleState::NeedsUpdate:
		return TEXT("NeedsUpdate");
	case EMountInspectorBundleState::UpToDate:
		return TEXT("UpToDate");
	case EMountInspectorBundleState::Unknown:
	default:
		return TEXT("Unknown");
	}
}

const TCHAR* LexToString(EMountInspectorBundleWarnings Warning)
{
	switch (Warning)
	{
	case EMountInspectorBundleWarnings::SplitPair:
		return TEXT("SplitPair");
	case EMountInspectorBundleWarnings::Partial:
		return TEXT("Partial");
	case EMountInspectorBundleWarnings::SubsetExcluded:
		return TEXT("SubsetExcluded");
	default:
		return TEXT("Unknown");
	}
}

void AppendBundleWarnings(EMountInspectorBundleWarnings Warnings, FStringBuilderBase& OutText)
{
	bool bFirst = true;
	for (const EMountInspectorBundleWarnings Warning : MakeFlagsRange(Warnings))
	{
		if (!bFirst)
		{
			OutText << TEXT(", ");
		}

		OutText << LexToString(Warning);
		bFirst = false;
	}
}

int32 FMountInspectorContainer::GetOrder() const
{
	for (const TOptional<FMountInspectorFileEntry>& File : Files)
	{
		if (File.IsSet() && File->Order != INDEX_NONE)
		{
			return File->Order;
		}
	}
	return INDEX_NONE;
}

bool FMountInspectorContainer::IsAnyFileMounted() const
{
	for (const TOptional<FMountInspectorFileEntry>& File : Files)
	{
		if (File.IsSet() && File->State == EMountInspectorEntryState::Mounted)
		{
			return true;
		}
	}
	return false;
}

#endif // UE_WITH_IODISPATCHER_DEBUG_INFO
