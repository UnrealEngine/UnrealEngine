// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "BuildSettings.h"
#include "Containers/StringView.h"
#include "Misc/CString.h"

namespace BuildSettings
{
	bool IsLicenseeVersion()
	{
		return ENGINE_IS_LICENSEE_VERSION;
	}

	int GetEngineVersionMajor()
	{
		return ENGINE_VERSION_MAJOR;
	}

	int GetEngineVersionMinor()
	{
		return ENGINE_VERSION_MINOR;
	}

	int GetEngineVersionHotfix()
	{
		return ENGINE_VERSION_HOTFIX;
	}

	const TCHAR* GetEngineVersionString()
	{
		return TEXT(ENGINE_VERSION_STRING);
	}

	int GetCurrentBuildSettingsVersion()
	{
		return CURRENT_BUILDSETTINGS_VERSION;
	}

	int GetLatestBuildSettingsVersion()
	{
		return LATEST_BUILDSETTINGS_VERSION;
	}

	int GetCurrentChangelist()
	{
		return CURRENT_CHANGELIST;
	}

	int GetCompatibleChangelist()
	{
		return COMPATIBLE_CHANGELIST;
	}

	const TCHAR* GetBranchName()
	{
		return TEXT(BRANCH_NAME);
	}
	
	const TCHAR* GetBuildDate()
	{
		return TEXT(__DATE__);
	}

	const TCHAR* GetBuildTime()
	{
		return TEXT(__TIME__);
	}

	const TCHAR* GetBuildVersion()
	{
		return TEXT(BUILD_VERSION);
	}

	bool IsPromotedBuild()
	{
		return ENGINE_IS_PROMOTED_BUILD;
	}
	
	bool IsWithDebugInfo()
	{
		return UE_WITH_DEBUG_INFO;
	}
	
	const TCHAR* GetBuildURL()
	{
		return TEXT(BUILD_SOURCE_URL);
	}

	const TCHAR* GetBuildUser()
	{
		return TEXT(BUILD_USER);
	}

	const TCHAR* GetBuildUserDomain()
	{
		return TEXT(BUILD_USERDOMAINNAME);
	}

	const TCHAR* GetBuildMachine()
	{
		return TEXT(BUILD_MACHINENAME);
	}

	bool IsFileSetLocallyModified(const TCHAR* Group)
	{
		#ifdef UE_LOCAL_MODIFIED_FILE_SET_WATCH_GROUPS
		const TCHAR* Entry = TEXT(UE_LOCAL_MODIFIED_FILE_SET_WATCH_GROUPS);
		while (*Entry != 0)
		{
			const TCHAR* EntryEnd = FCString::Strchr(Entry, ';');
			const int32 EntryLen = EntryEnd ? int32(EntryEnd - Entry) : FCString::Strlen(Entry);

			int32 MatchLen = 0;
			while (MatchLen < EntryLen && Group[MatchLen] != 0 && Entry[MatchLen] == Group[MatchLen])
			{
				++MatchLen;
			}
			if (MatchLen == EntryLen && Group[MatchLen] == 0)
			{
				return true;
			}

			if (!EntryEnd)
			{
				break;
			}
			Entry = EntryEnd + 1;
		}
		#endif

		return false;
	}

	const TCHAR* GetEngineDirectory()
	{
		#ifdef UE_ENGINE_DIRECTORY
		return TEXT(UE_ENGINE_DIRECTORY);
		#else
		return nullptr;
		#endif
	}

	const TCHAR* GetRelativeBaseDirectory()
	{
		#ifdef UE_RELATIVE_BASE_DIR
		return TEXT(UE_RELATIVE_BASE_DIR);
		#else
		return nullptr;
		#endif
	}

	const TCHAR* GetCmdRelativeBaseDirectory()
	{
		#ifdef UE_CMDLET_RELATIVE_BASE_DIR
		return TEXT(UE_CMDLET_RELATIVE_BASE_DIR);
		#else
		return nullptr;
		#endif
	}

	const TCHAR* GetTargetName()
	{
		#ifdef UE_BUILD_SETTINGS_TARGET_NAME
		return TEXT(UE_BUILD_SETTINGS_TARGET_NAME);
		#else
		return nullptr;
		#endif
	}

	const TCHAR* GetLiveCodingEngineDir()
	{
		#ifdef UE_LIVE_CODING_ENGINE_DIR
		return TEXT(UE_LIVE_CODING_ENGINE_DIR);
		#else
		return nullptr;
		#endif
	}

	const TCHAR* GetLiveCodingProject()
	{
		#ifdef UE_LIVE_CODING_PROJECT
		return TEXT(UE_LIVE_CODING_PROJECT);
		#else
		return nullptr;
		#endif
	}

	const TCHAR* GetLiveCodingTargetName()
	{
		#ifdef UE_LIVE_CODING_TARGET_NAME
		return TEXT(UE_LIVE_CODING_TARGET_NAME);
		#else
		return nullptr;
		#endif
	}

	uint64 GetPersistentAllocatorReserveSize()
	{
		return UE_PERSISTENT_ALLOCATOR_RESERVE_SIZE;
	}

	const char* GetVfsPaths()
	{
		return UE_VFS_PATHS;
	}

	const TCHAR* GetVfsPathsWide()
	{
		return TEXT(UE_VFS_PATHS);
	}

	bool GetVariable(const TCHAR* InName, TCHAR* OutValue, int OutValueCapacity)
	{
		#ifdef UE_BUILDSETTINGS_VARIABLES
		const TCHAR* Name = TEXT(UE_BUILDSETTINGS_VARIABLES);
		while (true)
		{
			const TCHAR* NameEnd = FCString::Strchr(Name, ';');
			if (!NameEnd)
			{
				return false;
			}

			const TCHAR* Value = NameEnd + 1;
			const TCHAR* ValueEnd = FCString::Strchr(Value, ';');

			const int32 NameLen = int32(NameEnd - Name);
			int32 MatchLen = 0;
			while (MatchLen < NameLen && InName[MatchLen] != 0 && Name[MatchLen] == InName[MatchLen])
			{
				++MatchLen;
			}
			if (MatchLen == NameLen && InName[MatchLen] == 0)
			{
				if (OutValue && OutValueCapacity > 0)
				{
					FStringView ValueView(Value, int32(ValueEnd - Value));

					const int32 CopyCount = ValueView.CopyString(OutValue, OutValueCapacity - 1, 0);
					OutValue[CopyCount] = 0;
				}
				return true;
			}

			Name = ValueEnd + 1;

		}
		#endif

		return false;
	}
}
