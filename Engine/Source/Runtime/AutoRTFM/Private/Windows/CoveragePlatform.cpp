// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "CoveragePlatform.h"

#if AUTORTFM_COVERAGE

#include "WindowsHeader.h"

#include <cstring>

namespace AutoRTFM::Coverage
{

namespace
{

// Copies the file name in Full, without directory or extension, into Out.
AUTORTFM_DISABLE bool CopyStem(const char* Full, char* Out, size_t Capacity)
{
	const char* Name = std::strrchr(Full, '\\');
	Name = Name ? Name + 1 : Full;

	// The extension says nothing a reader of a directory of these wants, and every
	// one of them would carry the same one.
	const char* const Extension = std::strrchr(Name, '.');
	const size_t Length = Extension ? static_cast<size_t>(Extension - Name) : std::strlen(Name);
	if (Length == 0 || Length >= Capacity)
	{
		return false;
	}

	std::memcpy(Out, Name, Length);
	Out[Length] = '\0';
	return true;
}

// Returns a loaded image's PE headers, or null if they do not look like PE
// headers.
AUTORTFM_DISABLE const IMAGE_NT_HEADERS* GetNtHeaders(HMODULE Module)
{
	const uintptr_t Base = reinterpret_cast<uintptr_t>(Module);
	const auto* const DosHeader = reinterpret_cast<const IMAGE_DOS_HEADER*>(Base);
	if (DosHeader->e_magic != IMAGE_DOS_SIGNATURE)
	{
		return nullptr;
	}

	const auto* const NtHeaders = reinterpret_cast<const IMAGE_NT_HEADERS*>(Base + DosHeader->e_lfanew);
	return NtHeaders->Signature == IMAGE_NT_SIGNATURE ? NtHeaders : nullptr;
}

// The PDB signature in the debug directory is the closest PE equivalent of a
// build id, being a GUID regenerated on every link plus an age.
AUTORTFM_DISABLE uint32_t GetLinkerBuildId(HMODULE Module, uint8_t* Out, uint32_t Capacity)
{
	const IMAGE_NT_HEADERS* const NtHeaders = GetNtHeaders(Module);
	if (!NtHeaders)
	{
		return 0;
	}

	const IMAGE_DATA_DIRECTORY& Directory =
		NtHeaders->OptionalHeader.DataDirectory[IMAGE_DIRECTORY_ENTRY_DEBUG];
	if (Directory.VirtualAddress == 0 || Directory.Size < sizeof(IMAGE_DEBUG_DIRECTORY))
	{
		return 0;
	}

	const uintptr_t Base = reinterpret_cast<uintptr_t>(Module);
	const auto* const Entries =
		reinterpret_cast<const IMAGE_DEBUG_DIRECTORY*>(Base + Directory.VirtualAddress);
	const uint32_t Count = Directory.Size / sizeof(IMAGE_DEBUG_DIRECTORY);

	for (uint32_t Index = 0; Index < Count; ++Index)
	{
		if (Entries[Index].Type != IMAGE_DEBUG_TYPE_CODEVIEW)
		{
			continue;
		}

		// CV_INFO_PDB70 is 'RSDS', a GUID, an age, then the pdb path.
		struct FCodeViewRecord
		{
			uint32_t Signature;
			GUID Guid;
			uint32_t Age;
		};

		// An entry whose data is not loaded with the image has no address, and
		// reading from the base would take the DOS header, which every image has,
		// as the GUID. Every such image would then share one build id, and their
		// coverage would be merged, so the entry is passed over.
		if (Entries[Index].SizeOfData < sizeof(FCodeViewRecord) || Entries[Index].AddressOfRawData == 0)
		{
			continue;
		}

		const auto* const Record = reinterpret_cast<const FCodeViewRecord*>(
			Base + Entries[Index].AddressOfRawData);

		// Only a PDB 7.0 record carries a GUID. An older format, such as the NB10
		// record of a PDB 2.0, lays out something else where the GUID would be.
		constexpr uint32_t RSDSSignature = 0x53445352;  // 'RSDS', read little-endian.
		if (Record->Signature != RSDSSignature)
		{
			continue;
		}

		const uint32_t Size = sizeof(Record->Guid) + sizeof(Record->Age);
		if (Size > Capacity)
		{
			return 0;
		}

		std::memcpy(Out, &Record->Guid, sizeof(Record->Guid));
		std::memcpy(Out + sizeof(Record->Guid), &Record->Age, sizeof(Record->Age));
		return Size;
	}

	return 0;
}

}  // anonymous namespace

bool GetImageInfo(const void* Address, FImageInfo& Out)
{
	HMODULE Module = nullptr;
	if (!GetModuleHandleExA(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT,
			static_cast<LPCSTR>(Address), &Module))
	{
		return false;
	}

	Out.bIsMainImage = Module == GetModuleHandleA(nullptr);

	char Full[MAX_PATH];
	const DWORD Length = GetModuleFileNameA(Module, Full, static_cast<DWORD>(sizeof(Full)));
	if (Length == 0 || Length >= sizeof(Full) || !CopyStem(Full, Out.Name, sizeof(Out.Name)))
	{
		Out.Name[0] = '\0';
	}

	Out.BuildIdSize = GetLinkerBuildId(Module, Out.BuildId, sizeof(Out.BuildId));
	return true;
}

uint64_t GetPageSize()
{
	SYSTEM_INFO Info{};
	GetSystemInfo(&Info);
	return Info.dwAllocationGranularity;
}

bool GetExecutableName(char* Out, size_t Capacity)
{
	if (Capacity == 0)
	{
		return false;
	}

	Out[0] = '\0';

	char Full[MAX_PATH];
	const DWORD Length = GetModuleFileNameA(nullptr, Full, static_cast<DWORD>(sizeof(Full)));
	if (Length == 0 || Length >= sizeof(Full))
	{
		return false;
	}

	return CopyStem(Full, Out, Capacity);
}

uint64_t GetProcessId()
{
	return GetCurrentProcessId();
}

bool GetWorkingDirectory(char* Out, size_t Capacity)
{
	if (Capacity == 0 || Capacity > MAXDWORD)
	{
		return false;
	}

	// A directory that does not fit reports the size it needs, counting its
	// terminator, and leaves Out as it was.
	const DWORD Length = GetCurrentDirectoryA(static_cast<DWORD>(Capacity), Out);
	if (Length == 0 || Length >= Capacity)
	{
		Out[0] = '\0';
		return false;
	}
	return true;
}

uint64_t GetWallClockNanoseconds()
{
	// A FILETIME counts 100 nanosecond intervals.
	FILETIME Now{};
	GetSystemTimePreciseAsFileTime(&Now);
	const uint64_t Intervals = (static_cast<uint64_t>(Now.dwHighDateTime) << 32) | Now.dwLowDateTime;
	return Intervals * 100;
}

bool GetEnvironmentValue(const char* Name, char* Buffer, size_t Capacity)
{
	if (Capacity == 0)
	{
		return false;
	}

	Buffer[0] = '\0';

	const DWORD Length = GetEnvironmentVariableA(Name, Buffer, static_cast<DWORD>(Capacity));
	return Length > 0 && Length < Capacity;
}

bool HasEnvironmentVariable(const char* Name)
{
	// Given no buffer, a variable that is set reports the size it needs,
	// counting its terminator, so even an empty one reports 1. Only a variable
	// that is not set reports 0.
	return GetEnvironmentVariableA(Name, nullptr, 0) > 0;
}

bool MakeDirectory(const char* Path)
{
	return CreateDirectoryA(Path, nullptr) || GetLastError() == ERROR_ALREADY_EXISTS;
}

bool OpenFile(const char* Path, FFile& Out)
{
	Out = FFile{};

	const HANDLE File = CreateFileA(Path, GENERIC_READ | GENERIC_WRITE,
		FILE_SHARE_READ | FILE_SHARE_WRITE, nullptr, OPEN_ALWAYS,
		FILE_ATTRIBUTE_NORMAL, nullptr);
	if (File == INVALID_HANDLE_VALUE)
	{
		return false;
	}

	Out.Handle = reinterpret_cast<uintptr_t>(File);
	Out.bOpen = true;
	return true;
}

uint64_t GetFileSize(const FFile& File)
{
	LARGE_INTEGER Size{};
	if (!File.bOpen || !GetFileSizeEx(reinterpret_cast<HANDLE>(File.Handle), &Size))
	{
		return 0;
	}
	return static_cast<uint64_t>(Size.QuadPart);
}

bool ReadAt(const FFile& File, uint64_t Offset, void* Data, uint64_t Size)
{
	if (Size == 0)
	{
		return true;
	}

	OVERLAPPED Overlapped{};
	Overlapped.Offset = static_cast<DWORD>(Offset & 0xFFFFFFFFu);
	Overlapped.OffsetHigh = static_cast<DWORD>(Offset >> 32);

	DWORD Read = 0;
	return ReadFile(reinterpret_cast<HANDLE>(File.Handle), Data, static_cast<DWORD>(Size), &Read, &Overlapped) &&
		Read == Size;
}

bool RecreateFile(const char* /* Path */, FFile& File)
{
	// Windows refuses to truncate a file that any process has mapped, which is
	// what keeps that process's mapping intact, so this fails rather than
	// replacing the file under it.
	LARGE_INTEGER Zero{};
	const HANDLE Handle = reinterpret_cast<HANDLE>(File.Handle);
	if (!SetFilePointerEx(Handle, Zero, nullptr, FILE_BEGIN) || !SetEndOfFile(Handle))
	{
		CloseFile(File);
		return false;
	}
	return true;
}

bool RemoveFile(const char* Path)
{
	// OpenFile does not share delete access, so this fails while any handle that
	// OpenFile made for the file is still open, in this process or any other.
	return DeleteFileA(Path) != 0;
}

bool PrepareFile(FFile& File, uint64_t Size)
{
	const HANDLE Handle = reinterpret_cast<HANDLE>(File.Handle);
	if (GetFileSize(File) != Size)
	{
		LARGE_INTEGER Length{};
		Length.QuadPart = static_cast<LONGLONG>(Size);
		if (!SetFilePointerEx(Handle, Length, nullptr, FILE_BEGIN) || !SetEndOfFile(Handle))
		{
			return false;
		}
	}

	// The mapping object is created here rather than in MapView so that a
	// failure to make one is a failure to prepare the coverage file at all.
	const HANDLE Mapping = CreateFileMappingA(Handle, nullptr, PAGE_READWRITE, 0, 0, nullptr);
	if (!Mapping)
	{
		return false;
	}

	File.Mapping = reinterpret_cast<uintptr_t>(Mapping);
	return true;
}

void CloseFile(FFile& File)
{
	// A view keeps its mapping object alive, and the mapping object keeps its
	// file, so both handles can go as soon as the view exists.
	if (File.Mapping)
	{
		CloseHandle(reinterpret_cast<HANDLE>(File.Mapping));
	}
	if (File.bOpen)
	{
		CloseHandle(reinterpret_cast<HANDLE>(File.Handle));
	}
	File = FFile{};
}

bool WriteAt(const FFile& File, uint64_t Offset, const void* Data, uint64_t Size)
{
	if (Size == 0)
	{
		return true;
	}

	OVERLAPPED Overlapped{};
	Overlapped.Offset = static_cast<DWORD>(Offset & 0xFFFFFFFFu);
	Overlapped.OffsetHigh = static_cast<DWORD>(Offset >> 32);

	DWORD Written = 0;
	return WriteFile(reinterpret_cast<HANDLE>(File.Handle), Data, static_cast<DWORD>(Size), &Written, &Overlapped) &&
		Written == Size;
}

uint8_t* MapView(const FFile& File, uint64_t FileOffset, uint64_t Size)
{
	if (!File.Mapping)
	{
		return nullptr;
	}

	return static_cast<uint8_t*>(MapViewOfFile(reinterpret_cast<HANDLE>(File.Mapping), FILE_MAP_ALL_ACCESS,
		static_cast<DWORD>(FileOffset >> 32), static_cast<DWORD>(FileOffset & 0xFFFFFFFFu),
		static_cast<SIZE_T>(Size)));
}

void UnmapView(uint8_t* View, uint64_t /* Size */)
{
	UnmapViewOfFile(View);
}

void FlushView(uint8_t* View, uint64_t Size)
{
	FlushViewOfFile(View, static_cast<SIZE_T>(Size));
}

void ReleaseBitmapPages(uint8_t* /* Start */, uint64_t /* Size */)
{
	// The array is image data the loader mapped, and an image's pages cannot be
	// released independently of the image. A page no mark reached before the
	// export stays clean once the bias points past it, so it costs address space
	// rather than memory. A page marked before the export is a private
	// copy-on-write page and keeps costing memory while the image is loaded.
}

void InstallForkHandlers(void (* /* Prepare */)(), void (* /* Parent */)(), void (* /* Child */)())
{
	// Windows has no fork, so no process ever inherits another's mappings.
}

}  // namespace AutoRTFM::Coverage

#endif  // AUTORTFM_COVERAGE
