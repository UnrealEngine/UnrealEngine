// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "ArtifactInstallDiskSpace.h"

#include "Containers/Array.h"
#include "Containers/StringConv.h"
#include "GenericPlatform/GenericPlatformFile.h"
#include "HAL/PlatformFileManager.h"
#include "Math/NumericLimits.h"
#include "Math/UnrealMathUtility.h"
#include "Misc/Paths.h"

#if PLATFORM_WINDOWS
#include "Windows/WindowsHWrapper.h"
#elif PLATFORM_MAC || PLATFORM_LINUX
#include <errno.h>
#include <fcntl.h>
#include <sys/stat.h>
#include <unistd.h>
#if PLATFORM_MAC
#include <sys/mount.h>
#else
#include <sys/statvfs.h>
#endif
#endif

namespace UE::ArtifactInstaller::Private
{
namespace
{
// Keep the separator so roots such as C:/ and / remain absolute.
FString ParentDirectory(const FString& Path)
{
	FString WithoutTrailingSlash = Path;
	while (WithoutTrailingSlash.Len() > 1 && WithoutTrailingSlash.EndsWith(TEXT("/")))
	{
		WithoutTrailingSlash.LeftChopInline(1);
	}
	int32 Slash = INDEX_NONE;
	return WithoutTrailingSlash.FindLastChar(TEXT('/'), Slash) ? WithoutTrailingSlash.Left(Slash + 1) : FString();
}

#if PLATFORM_WINDOWS
bool IsUncShareRoot(const FString& Directory)
{
	const int32 Start = Directory.StartsWith(TEXT("//?/UNC/"), ESearchCase::IgnoreCase) ? 8
		: (Directory.StartsWith(TEXT("//")) && !Directory.StartsWith(TEXT("//?/")) ? 2 : INDEX_NONE);
	if (Start == INDEX_NONE) { return false; }
	const int32 ServerEnd = Directory.Find(TEXT("/"), ESearchCase::CaseSensitive, ESearchDir::FromStart, Start);
	if (ServerEnd == INDEX_NONE) { return true; }
	const int32 ShareEnd = Directory.Find(TEXT("/"), ESearchCase::CaseSensitive, ESearchDir::FromStart, ServerEnd + 1);
	return ShareEnd == INDEX_NONE || ShareEnd == Directory.Len() - 1;
}

FString PrefixLongNativePath(const FString& Native)
{
	if (Native.Len() < MAX_PATH || Native.StartsWith(TEXT("\\\\?\\")))
	{
		return Native;
	}
	return Native.StartsWith(TEXT("\\\\")) ? TEXT("\\\\?\\UNC\\") + Native.Mid(2) : TEXT("\\\\?\\") + Native;
}

FString NativePath(const FString& Path)
{
	FString Native = Path.Replace(TEXT("/"), TEXT("\\"));
	// CreateFile opens a directory by name, without a trailing separator,
	// except when the name is a drive or volume root.
	int32 GuidEnd = INDEX_NONE;
	const bool bGuidRoot = Native.StartsWith(TEXT("\\\\?\\Volume{"), ESearchCase::IgnoreCase)
		&& Native.FindChar(TEXT('}'), GuidEnd) && GuidEnd == Native.Len() - 2;
	if (Native.EndsWith(TEXT("\\")) && Native.Len() > 3
		&& !(Native.Len() == 7 && Native.StartsWith(TEXT("\\\\?\\")) && Native[5] == TEXT(':'))
		&& !bGuidRoot)
	{
		Native.LeftChopInline(1);
	}
	return PrefixLongNativePath(Native);
}

bool FinalPath(HANDLE Handle, DWORD VolumeName, FString& OutPath)
{
	const DWORD Size = ::GetFinalPathNameByHandleW(Handle, nullptr, 0, FILE_NAME_NORMALIZED | VolumeName);
	if (Size == 0) { return false; }
	TArray<TCHAR> Buffer;
	Buffer.SetNumUninitialized(Size + 1);
	const DWORD Length = ::GetFinalPathNameByHandleW(Handle, Buffer.GetData(), Buffer.Num(), FILE_NAME_NORMALIZED | VolumeName);
	if (Length == 0 || Length >= static_cast<DWORD>(Buffer.Num())) { return false; }
	OutPath = FString::ConstructFromPtrSize(Buffer.GetData(), static_cast<int32>(Length));
	return true;
}

bool VolumeIdForHandle(HANDLE Handle, FString& OutId)
{
	FString FinalDirectory;
	if (FinalPath(Handle, VOLUME_NAME_GUID, FinalDirectory) && FinalDirectory.StartsWith(TEXT("\\\\?\\Volume{"), ESearchCase::IgnoreCase))
	{
		int32 End = INDEX_NONE;
		if (FinalDirectory.FindChar(TEXT('}'), End) && FinalDirectory.Len() > End + 1 && FinalDirectory[End + 1] == TEXT('\\'))
		{
			OutId = FinalDirectory.Left(End + 2).ToLower();
			return true;
		}
	}

	// A remote share has no volume GUID. Group by the resolved UNC share name;
	// Windows does not tell us whether two share names use the same backing disk.
	if (!FinalPath(Handle, VOLUME_NAME_DOS, FinalDirectory) || !FinalDirectory.StartsWith(TEXT("\\\\?\\UNC\\"), ESearchCase::IgnoreCase))
	{
		return false;
	}
	const int32 ServerEnd = FinalDirectory.Find(TEXT("\\"), ESearchCase::CaseSensitive, ESearchDir::FromStart, 8);
	if (ServerEnd == INDEX_NONE || ServerEnd == 8) { return false; }
	const int32 ShareEnd = FinalDirectory.Find(TEXT("\\"), ESearchCase::CaseSensitive, ESearchDir::FromStart, ServerEnd + 1);
	if (ShareEnd == ServerEnd + 1 || (ShareEnd == INDEX_NONE && FinalDirectory.Len() == ServerEnd + 1)) { return false; }
	OutId = FinalDirectory.Left(ShareEnd == INDEX_NONE ? FinalDirectory.Len() : ShareEnd).ToLower();
	return true;
}
#endif
}

bool ProbeInstallDiskSpace(const FString& TargetFilename, FArtifactInstallDiskSpaceVolume& OutVolume)
{
	OutVolume = FArtifactInstallDiskSpaceVolume();
	if (TargetFilename.IsEmpty()) { return false; }
	IPlatformFile& Disk = FPlatformFileManager::Get().GetPlatformFile();
	FString FullPath = FPaths::ConvertRelativePathToFull(Disk.ConvertToAbsolutePathForExternalAppForWrite(*TargetFilename));
	FullPath.ReplaceInline(TEXT("\\"), TEXT("/"));
	FString Directory = ParentDirectory(FullPath);
	while (!Directory.IsEmpty())
	{
#if PLATFORM_WINDOWS
		FString NativeDirectory = NativePath(Directory);
		HANDLE Handle = ::CreateFileW(*NativeDirectory, FILE_READ_ATTRIBUTES, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE,
			nullptr, OPEN_EXISTING, FILE_FLAG_BACKUP_SEMANTICS, nullptr);
		if (Handle != INVALID_HANDLE_VALUE)
		{
			FString Id;
			BY_HANDLE_FILE_INFORMATION Info;
			const bool bResolved = ::GetFileInformationByHandle(Handle, &Info)
				&& (Info.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) && VolumeIdForHandle(Handle, Id);
			::CloseHandle(Handle);
			if (!bResolved) { return false; }
			if (!NativeDirectory.EndsWith(TEXT("\\"))) { NativeDirectory += TEXT("\\"); }
			NativeDirectory = PrefixLongNativePath(NativeDirectory);
			ULARGE_INTEGER Available;
			if (!::GetDiskFreeSpaceExW(*NativeDirectory, &Available, nullptr, nullptr)) { return false; }
			OutVolume.Id = MoveTemp(Id);
			OutVolume.FreeBytes = Available.QuadPart;
			return true;
		}
		const DWORD Error = ::GetLastError();
		if (Error != ERROR_FILE_NOT_FOUND && Error != ERROR_PATH_NOT_FOUND) { return false; }
		if (IsUncShareRoot(Directory)) { return false; }
#elif PLATFORM_MAC || PLATFORM_LINUX
		const int Descriptor = ::open(TCHAR_TO_UTF8(*Directory), O_RDONLY | O_DIRECTORY);
		if (Descriptor >= 0)
		{
			struct stat Info;
#if PLATFORM_MAC
			struct statfs Space;
			const bool bOk = ::fstat(Descriptor, &Info) == 0 && ::fstatfs(Descriptor, &Space) == 0;
#else
			struct statvfs Space;
			const bool bOk = ::fstat(Descriptor, &Info) == 0 && ::fstatvfs(Descriptor, &Space) == 0;
#endif
			::close(Descriptor);
			if (!bOk) { return false; }
			const uint64 Blocks = static_cast<uint64>(Space.f_bavail);
#if PLATFORM_MAC
			const uint64 BlockSize = static_cast<uint64>(Space.f_bsize);
#else
			const uint64 BlockSize = static_cast<uint64>(Space.f_frsize);
#endif
			OutVolume.Id = FString::Printf(TEXT("%llu"), static_cast<unsigned long long>(Info.st_dev));
			OutVolume.FreeBytes = BlockSize && Blocks > TNumericLimits<uint64>::Max() / BlockSize
				? TNumericLimits<uint64>::Max() : Blocks * BlockSize;
			return true;
		}
		if (errno != ENOENT) { return false; }
#else
		return false;
#endif
		const FString Parent = ParentDirectory(Directory);
		if (Parent.IsEmpty() || Parent == Directory) { return false; }
		Directory = Parent;
	}
	return false;
}

TOptional<FArtifactInstallDiskSpaceResult> FindInstallDiskSpaceFailure(
	TConstArrayView<FArtifactInstallDiskSpaceFile> Files,
	TFunctionRef<bool(const FString&, FArtifactInstallDiskSpaceVolume&)> Probe,
	TArray<FArtifactInstallDiskSpaceSnapshot>& OutDestinations,
	bool bForceFailure)
{
	OutDestinations.Reset();
	struct FGroup
	{
		FString Id;
		FArtifactInstallDiskSpaceResult Result;
		int32 FirstFileIndex = INDEX_NONE;
	};
	TArray<FGroup> Groups;
	for (int32 FileIndex = 0; FileIndex < Files.Num(); ++FileIndex)
	{
		const FArtifactInstallDiskSpaceFile& File = Files[FileIndex];
		FArtifactInstallDiskSpaceVolume Volume;
		if (!Probe(File.Filename, Volume) || Volume.Id.IsEmpty())
		{
			FGroup& Group = Groups.AddDefaulted_GetRef();
			Group.Result = { File.Filename, File.RequiredBytes, 0, true };
			continue;
		}
		FGroup* Group = Groups.FindByPredicate([&Volume](const FGroup& Candidate) { return Candidate.Id == Volume.Id; });
		if (!Group)
		{
			Group = &Groups.AddDefaulted_GetRef();
			Group->Id = MoveTemp(Volume.Id);
			Group->Result = { File.Filename, File.RequiredBytes, Volume.FreeBytes, false };
			Group->FirstFileIndex = FileIndex;
		}
		else
		{
			Group->Result.FreeBytes = FMath::Min(Group->Result.FreeBytes, Volume.FreeBytes);
			if (File.RequiredBytes > TNumericLimits<uint64>::Max() - Group->Result.RequiredBytes)
			{
				Group->Result.RequiredBytes = TNumericLimits<uint64>::Max();
				Group->Result.bProbeFailed = true;
			}
			else
			{
				Group->Result.RequiredBytes += File.RequiredBytes;
			}
		}
	}
	for (FGroup& Group : Groups)
	{
		if (bForceFailure && !Group.Result.bProbeFailed && Group.Result.RequiredBytes > 0) { Group.Result.FreeBytes = 0; }
		if (Group.Result.bProbeFailed || Group.Result.RequiredBytes > Group.Result.FreeBytes) { return Group.Result; }
	}
	OutDestinations.Reserve(Groups.Num());
	for (const FGroup& Group : Groups)
	{
		OutDestinations.Add({ Group.FirstFileIndex, Group.Result.FreeBytes });
	}
	return TOptional<FArtifactInstallDiskSpaceResult>();
}
}
