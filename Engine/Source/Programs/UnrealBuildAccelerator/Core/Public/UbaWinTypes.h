// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include <winternl.h>

struct FILE_DIRECTORY_INFORMATION {
	ULONG         NextEntryOffset;
	ULONG         FileIndex;
	LARGE_INTEGER CreationTime;
	LARGE_INTEGER LastAccessTime;
	LARGE_INTEGER LastWriteTime;
	LARGE_INTEGER ChangeTime;
	LARGE_INTEGER EndOfFile;
	LARGE_INTEGER AllocationSize;
	ULONG         FileAttributes;
	ULONG         FileNameLength;
	WCHAR         FileName[1];
};

struct FILE_FULL_DIR_INFORMATION {
	ULONG         NextEntryOffset;
	ULONG         FileIndex;
	LARGE_INTEGER CreationTime;
	LARGE_INTEGER LastAccessTime;
	LARGE_INTEGER LastWriteTime;
	LARGE_INTEGER ChangeTime;
	LARGE_INTEGER EndOfFile;
	LARGE_INTEGER AllocationSize;
	ULONG         FileAttributes;
	ULONG         FileNameLength;
	ULONG         EaSize;
	WCHAR         FileName[1];
};

struct FILE_ID_BOTH_DIR_INFORMATION {
	ULONG         NextEntryOffset;
	ULONG         FileIndex;
	LARGE_INTEGER CreationTime;
	LARGE_INTEGER LastAccessTime;
	LARGE_INTEGER LastWriteTime;
	LARGE_INTEGER ChangeTime;
	LARGE_INTEGER EndOfFile;
	LARGE_INTEGER AllocationSize;
	ULONG         FileAttributes;
	ULONG         FileNameLength;
	ULONG         EaSize;
	CCHAR         ShortNameLength;
	WCHAR         ShortName[12];
	LARGE_INTEGER FileId;
	WCHAR         FileName[1];
};

struct FILE_BASIC_INFORMATION {
	LARGE_INTEGER CreationTime;
	LARGE_INTEGER LastAccessTime;
	LARGE_INTEGER LastWriteTime;
	LARGE_INTEGER ChangeTime;
	ULONG FileAttributes;
};

struct FILE_NETWORK_OPEN_INFORMATION
{
	LARGE_INTEGER CreationTime;
	LARGE_INTEGER LastAccessTime;
	LARGE_INTEGER LastWriteTime;
	LARGE_INTEGER ChangeTime;
	LARGE_INTEGER AllocationSize;
	LARGE_INTEGER EndOfFile;
	ULONG FileAttributes;
};

constexpr FILE_INFORMATION_CLASS FileBasicInformation = (FILE_INFORMATION_CLASS)4;
constexpr FILE_INFORMATION_CLASS FileNameInformation = (FILE_INFORMATION_CLASS)9;
constexpr FILE_INFORMATION_CLASS FileRenameInformation = (FILE_INFORMATION_CLASS)10;
constexpr FILE_INFORMATION_CLASS FileDispositionInformation = (FILE_INFORMATION_CLASS)13;
constexpr FILE_INFORMATION_CLASS FileAllInformation = (FILE_INFORMATION_CLASS)18;
constexpr FILE_INFORMATION_CLASS FileNetworkOpenInformation = (FILE_INFORMATION_CLASS)34;
constexpr FILE_INFORMATION_CLASS FileNormalizedNameInformation = (FILE_INFORMATION_CLASS)35;
constexpr FILE_INFORMATION_CLASS FileIdBothDirectoryInformation = (FILE_INFORMATION_CLASS)37;
constexpr FILE_INFORMATION_CLASS FileIsRemoteDeviceInformation = (FILE_INFORMATION_CLASS)51;
constexpr FILE_INFORMATION_CLASS FileIdInformation = (FILE_INFORMATION_CLASS)59;
constexpr FILE_INFORMATION_CLASS FileRenameInformationEx = (FILE_INFORMATION_CLASS)65;

constexpr OBJECT_INFORMATION_CLASS ObjectNameInformation = (OBJECT_INFORMATION_CLASS)1;

enum FS_INFORMATION_CLASS {};

constexpr FS_INFORMATION_CLASS FileFsVolumeInformation = (FS_INFORMATION_CLASS)1;
constexpr FS_INFORMATION_CLASS FileFsDeviceInformation = (FS_INFORMATION_CLASS)4;
