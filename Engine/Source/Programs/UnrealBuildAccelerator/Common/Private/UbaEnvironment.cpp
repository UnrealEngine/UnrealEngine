// Copyright Epic Games, Inc. All Rights Reserved.

#include "UbaEnvironment.h"
#include "UbaStringBuffer.h"

namespace uba
{
#if PLATFORM_WINDOWS
	u64 GetMaxPageFileSize(Logger& logger, MEMORYSTATUSEX& memStatus)
	{
		tchar systemDrive = 'c';
		{
			tchar temp[32];
			if (GetEnvironmentVariableW(TC("SystemDrive"), temp, 32))
				systemDrive = ToLower(temp[0]);
		}

		u64 maxPageSize = 0;
		wchar_t str[1024];
		DWORD strBytes = sizeof(str);
		LSTATUS res = RegGetValueW(HKEY_LOCAL_MACHINE, TC("SYSTEM\\CurrentControlSet\\Control\\Session Manager\\Memory Management"), TC("PagingFiles"), RRF_RT_REG_MULTI_SZ, NULL, str, &strBytes);
		if (res == ERROR_SUCCESS)
		{
			DWORD pagefileOnOsVolume = 0;
			DWORD pagefileOnOsVolumeSize = 4;
			RegGetValueW(HKEY_LOCAL_MACHINE, TC("SYSTEM\\CurrentControlSet\\Control\\Session Manager\\Memory Management"), TC("PagefileOnOsVolume"), RRF_RT_DWORD, NULL, &pagefileOnOsVolume, &pagefileOnOsVolumeSize);

			wchar_t* line = str;
			for (; size_t lineLen = wcslen(line); line += lineLen + 1)
			{
				if (lineLen < 3)
					continue;

				u64 maxSizeMb = 0;

				StringBuffer<8> drive;
				drive.Append(line, 3); // Get drive root path

				if (drive[0] == '?') // Drive '?' can exist when "Automatically manage paging file size for all drives".. 
				{
					// We can use ExistingPageFiles registry key to figure out which drive...
					// This key can contain multiple page files normally.. have no idea if it can contain multiple when drive is '?'.. but for now, just use the first
					wchar_t str2[1024];
					DWORD str2Bytes = sizeof(str2);
					res = RegGetValueW(HKEY_LOCAL_MACHINE, TC("SYSTEM\\CurrentControlSet\\Control\\Session Manager\\Memory Management"), TC("ExistingPageFiles"), RRF_RT_REG_MULTI_SZ, NULL, str2, &str2Bytes);
					if (res != ERROR_SUCCESS)
						continue;

					auto colon = wcschr(str2, ':'); // Path is something like \??\C:\pagefile.sys or similar.. let's search for : and use character in front of it.
					if (colon == nullptr || colon == str2)
						continue;

					drive[0] = colon[-1];

					if (pagefileOnOsVolume && ToLower(drive[0]) != systemDrive)
						continue;
				}
				else if (!pagefileOnOsVolume || ToLower(drive[0]) == systemDrive)
				{
					const wchar_t* maxSizeStr = wcsrchr(line, ' ');
						
					if (!maxSizeStr || !StringBuffer<32>(maxSizeStr + 1).Parse(maxSizeMb))
					{
						logger.Warning(TC("Unrecognized page file information format (please report): %s"), line);
						continue;
					}

					if (maxSizeMb) // Custom set page file size
					{
						maxPageSize += maxSizeMb * 1024 * 1024;
						continue;
					}
				}
				else
				{
					logger.Warning(TC("Page file is set on drive %c: but registry key value PagefileOnOsVolume is set to 1. Fix registry"), drive[0]);
				}

				// Max possible system-managed page file
				maxSizeMb = Max(u64(memStatus.ullTotalPhys) * 3, 4ull * 1024 * 1024 * 1024);

				// Check if disk is limiting factor of system-managed page file
				// Page file can be max 1/8 of volume size and ofc not more than free space
				ULARGE_INTEGER totalNumberOfBytes;
				ULARGE_INTEGER totalNumberOfFreeBytes;
				if (!GetDiskFreeSpaceExW(drive.data, NULL, &totalNumberOfBytes, &totalNumberOfFreeBytes))
					return logger.Error(TC("GetDiskFreeSpaceExW failed to get information about %s (%s)"), drive.data, LastErrorToText().data);

				u64 maxDiskPageFileSize = Min(totalNumberOfBytes.QuadPart / 8, totalNumberOfFreeBytes.QuadPart);
				maxPageSize += Min(maxDiskPageFileSize, maxSizeMb);
			}
		}
		return maxPageSize;
	}
#endif

	bool GetMemoryInfo(Logger& logger, u64& outAvailable, u64& outTotal, u64* outMaxPageFileSize)
	{
		if (outMaxPageFileSize)
			*outMaxPageFileSize = 0;

#if PLATFORM_WINDOWS
		MEMORYSTATUSEX memStatus = { sizeof(memStatus) };
		if (!GlobalMemoryStatusEx(&memStatus))
		{
			outAvailable = 0;
			outTotal = 0;
			return logger.Error(TC("Failed to get global memory status (%s)"), LastErrorToText().data);
		}

		// Page file can grow and we want to use the absolute max size to figure out when we need to wait to start new processes
		static u64 maxPageSize = GetMaxPageFileSize(logger, memStatus);

		if (outMaxPageFileSize)
			*outMaxPageFileSize = maxPageSize;

		u64 currentPageSize = memStatus.ullTotalPageFile - memStatus.ullTotalPhys;
		if (currentPageSize < maxPageSize)
		{
			outTotal = memStatus.ullTotalPhys + maxPageSize;
			outAvailable = memStatus.ullAvailPageFile + (maxPageSize - currentPageSize);
		}
		else
		{
			outTotal = memStatus.ullTotalPageFile;
			outAvailable = memStatus.ullAvailPageFile;
		}
#else
		u64 memKb;
		GetPhysicallyInstalledSystemMemory(memKb);
		outTotal = memKb*1024*1024;
		outAvailable = outTotal;
#endif
		return true;
	}
}
