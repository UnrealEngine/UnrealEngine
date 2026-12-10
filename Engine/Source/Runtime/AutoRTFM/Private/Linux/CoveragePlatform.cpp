// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "CoveragePlatform.h"

#if AUTORTFM_COVERAGE

#include <cerrno>
#include <climits>
#include <cstdlib>
#include <cstring>
#include <ctime>
#include <elf.h>
#include <fcntl.h>
#include <link.h>
#include <pthread.h>
#include <sys/mman.h>
#include <sys/stat.h>
#include <unistd.h>

namespace AutoRTFM::Coverage
{

namespace
{

// Copies the file name in Full, without directory, into Out. A shared library's
// `.so` and any version after it are dropped, so that libFoo.so.1 is named
// libFoo, the way an executable's name carries no extension either. Only a
// whole `.so` component counts, so libFoo.solver.so is named libFoo.solver.
// rtfmcov's imageStem names an image the same way.
AUTORTFM_DISABLE bool CopyStem(const char* Full, char* Out, size_t Capacity)
{
	const char* Name = std::strrchr(Full, '/');
	Name = Name ? Name + 1 : Full;

	const char* Extension = nullptr;
	for (const char* Cursor = std::strstr(Name, ".so"); Cursor; Cursor = std::strstr(Cursor + 1, ".so"))
	{
		if (Cursor > Name && (Cursor[3] == '\0' || Cursor[3] == '.'))
		{
			Extension = Cursor;
			break;
		}
	}

	const size_t Length = Extension ? static_cast<size_t>(Extension - Name) : std::strlen(Name);
	if (Length == 0 || Length >= Capacity)
	{
		return false;
	}

	std::memcpy(Out, Name, Length);
	Out[Length] = '\0';
	return true;
}

// Searches one PT_NOTE segment for the GNU build id. Each note's name and
// descriptor are padded to the segment's alignment, which is 4 for most notes
// and 8 for .note.gnu.property on a 64-bit target.
AUTORTFM_DISABLE uint32_t ReadBuildId(const void* NoteStart, uint64_t NoteSize, uint64_t Alignment, uint8_t* Out, uint32_t Capacity)
{
	if (!NoteStart)
	{
		return 0;
	}

	const auto* Cursor = static_cast<const uint8_t*>(NoteStart);
	const uint8_t* const End = Cursor + NoteSize;

	while (Cursor + sizeof(ElfW(Nhdr)) <= End)
	{
		const auto& Note = *reinterpret_cast<const ElfW(Nhdr)*>(Cursor);
		const uint8_t* const Name = Cursor + sizeof(ElfW(Nhdr));
		const uint8_t* const Descriptor = Name + AlignUp(Note.n_namesz, Alignment);
		const uint8_t* const Next = Descriptor + AlignUp(Note.n_descsz, Alignment);

		if (Next > End)
		{
			break;
		}

		if (Note.n_type == NT_GNU_BUILD_ID && Note.n_namesz == 4 &&
			std::memcmp(Name, "GNU", 4) == 0 && Note.n_descsz <= Capacity)
		{
			std::memcpy(Out, Descriptor, Note.n_descsz);
			return Note.n_descsz;
		}

		Cursor = Next;
	}

	return 0;
}

struct FImageSearch
{
	uintptr_t Address = 0;
	int Visited = 0;

	bool bFound = false;
	bool bIsMainImage = false;
	const char* Name = nullptr;
	uint32_t BuildIdSize = 0;
	uint8_t BuildId[sizeof(FImageInfo::BuildId)] = {};
};

AUTORTFM_DISABLE int FindImageCallback(struct dl_phdr_info* Info, size_t /* Size */, void* Data)
{
	FImageSearch& Search = *static_cast<FImageSearch*>(Data);

	// dl_iterate_phdr visits the main program first.
	const bool bIsMainImage = Search.Visited++ == 0;

	bool bContains = false;
	for (int Index = 0; Index < Info->dlpi_phnum && !bContains; ++Index)
	{
		const ElfW(Phdr)& Header = Info->dlpi_phdr[Index];
		if (Header.p_type != PT_LOAD)
		{
			continue;
		}

		const uintptr_t Begin = Info->dlpi_addr + Header.p_vaddr;
		bContains = Search.Address >= Begin && Search.Address < Begin + Header.p_memsz;
	}

	if (!bContains)
	{
		return 0;  // Keep looking.
	}

	Search.bFound = true;
	Search.bIsMainImage = bIsMainImage;
	Search.Name = Info->dlpi_name;

	// The linker groups notes into one PT_NOTE per run of equal alignment, so an
	// image can have several. The 8-byte aligned .note.gnu.property that CET and
	// BTI add gets a segment of its own, usually ahead of the one holding the
	// build id, so every segment is searched.
	for (int Index = 0; Index < Info->dlpi_phnum && Search.BuildIdSize == 0; ++Index)
	{
		const ElfW(Phdr)& Header = Info->dlpi_phdr[Index];
		if (Header.p_type == PT_NOTE)
		{
			Search.BuildIdSize = ReadBuildId(reinterpret_cast<const void*>(Info->dlpi_addr + Header.p_vaddr),
				Header.p_memsz, Header.p_align == 8 ? 8 : 4, Search.BuildId, sizeof(Search.BuildId));
		}
	}

	return 1;  // Found it.
}

}  // anonymous namespace

bool GetImageInfo(const void* Address, FImageInfo& Out)
{
	FImageSearch Search;
	Search.Address = reinterpret_cast<uintptr_t>(Address);
	dl_iterate_phdr(&FindImageCallback, &Search);
	if (!Search.bFound)
	{
		return false;
	}

	Out.bIsMainImage = Search.bIsMainImage;

	// The loader reports the main program with an empty name, so it is named the
	// way the executable is.
	const bool bNamed = Search.Name && Search.Name[0] != '\0'
		? CopyStem(Search.Name, Out.Name, sizeof(Out.Name))
		: GetExecutableName(Out.Name, sizeof(Out.Name));
	if (!bNamed)
	{
		Out.Name[0] = '\0';
	}

	static_assert(sizeof(Out.BuildId) == sizeof(Search.BuildId));
	Out.BuildIdSize = Search.BuildIdSize;
	std::memcpy(Out.BuildId, Search.BuildId, sizeof(Out.BuildId));
	return true;
}

uint64_t GetPageSize()
{
	const long Size = sysconf(_SC_PAGESIZE);
	return Size > 0 ? static_cast<uint64_t>(Size) : 4096;
}

bool GetExecutableName(char* Out, size_t Capacity)
{
	if (Capacity == 0)
	{
		return false;
	}

	Out[0] = '\0';

	char Full[PATH_MAX];
	const ssize_t Length = readlink("/proc/self/exe", Full, sizeof(Full) - 1);
	if (Length <= 0)
	{
		return false;
	}
	Full[Length] = '\0';

	const char* Name = std::strrchr(Full, '/');
	Name = Name ? Name + 1 : Full;

	const size_t NameLength = std::strlen(Name);
	if (NameLength == 0 || NameLength >= Capacity)
	{
		return false;
	}

	std::memcpy(Out, Name, NameLength + 1);
	return true;
}

uint64_t GetProcessId()
{
	return static_cast<uint64_t>(getpid());
}

bool GetWorkingDirectory(char* Out, size_t Capacity)
{
	if (Capacity == 0)
	{
		return false;
	}

	if (!getcwd(Out, Capacity))
	{
		Out[0] = '\0';
		return false;
	}
	return true;
}

uint64_t GetWallClockNanoseconds()
{
	timespec Now{};
	clock_gettime(CLOCK_REALTIME, &Now);
	return static_cast<uint64_t>(Now.tv_sec) * 1000000000ull + static_cast<uint64_t>(Now.tv_nsec);
}

bool GetEnvironmentValue(const char* Name, char* Buffer, size_t Capacity)
{
	if (Capacity == 0)
	{
		return false;
	}

	Buffer[0] = '\0';

	const char* const Value = std::getenv(Name);
	if (!Value)
	{
		return false;
	}

	const size_t Length = std::strlen(Value);
	if (Length >= Capacity)
	{
		return false;
	}

	std::memcpy(Buffer, Value, Length + 1);
	return true;
}

bool HasEnvironmentVariable(const char* Name)
{
	return std::getenv(Name) != nullptr;
}

bool MakeDirectory(const char* Path)
{
	return mkdir(Path, 0755) == 0 || errno == EEXIST;
}

bool OpenFile(const char* Path, FFile& Out)
{
	Out = FFile{};

	const int Descriptor = open(Path, O_RDWR | O_CREAT | O_CLOEXEC, 0644);
	if (Descriptor < 0)
	{
		return false;
	}

	Out.Handle = static_cast<uintptr_t>(Descriptor);
	Out.bOpen = true;
	return true;
}

uint64_t GetFileSize(const FFile& File)
{
	struct stat Status{};
	if (!File.bOpen || fstat(static_cast<int>(File.Handle), &Status) != 0)
	{
		return 0;
	}
	return static_cast<uint64_t>(Status.st_size);
}

bool ReadAt(const FFile& File, uint64_t Offset, void* Data, uint64_t Size)
{
	auto* Cursor = static_cast<uint8_t*>(Data);
	uint64_t Remaining = Size;
	uint64_t Position = Offset;

	while (Remaining > 0)
	{
		const ssize_t Read = pread(static_cast<int>(File.Handle), Cursor,
			static_cast<size_t>(Remaining), static_cast<off_t>(Position));
		if (Read <= 0)
		{
			return false;
		}

		Cursor += Read;
		Position += static_cast<uint64_t>(Read);
		Remaining -= static_cast<uint64_t>(Read);
	}

	return true;
}

bool RecreateFile(const char* Path, FFile& File)
{
	// Unlinking leaves the old file alive for as long as anything maps it, so a
	// process still marking through a mapping of it carries on undisturbed, and
	// the path names a new file from here on.
	CloseFile(File);
	if (unlink(Path) != 0 && errno != ENOENT)
	{
		return false;
	}
	return OpenFile(Path, File);
}

bool RemoveFile(const char* Path)
{
	return unlink(Path) == 0;
}

bool PrepareFile(FFile& File, uint64_t Size)
{
	return GetFileSize(File) == Size || ftruncate(static_cast<int>(File.Handle), static_cast<off_t>(Size)) == 0;
}

void CloseFile(FFile& File)
{
	// A mapping outlives the descriptor it was made from.
	if (File.bOpen)
	{
		close(static_cast<int>(File.Handle));
	}
	File = FFile{};
}

bool WriteAt(const FFile& File, uint64_t Offset, const void* Data, uint64_t Size)
{
	const auto* Cursor = static_cast<const uint8_t*>(Data);
	uint64_t Remaining = Size;
	uint64_t Position = Offset;

	while (Remaining > 0)
	{
		const ssize_t Written = pwrite(static_cast<int>(File.Handle), Cursor,
			static_cast<size_t>(Remaining), static_cast<off_t>(Position));
		if (Written <= 0)
		{
			return false;
		}

		Cursor += Written;
		Position += static_cast<uint64_t>(Written);
		Remaining -= static_cast<uint64_t>(Written);
	}

	return true;
}

uint8_t* MapView(const FFile& File, uint64_t FileOffset, uint64_t Size)
{
	if (!File.bOpen)
	{
		return nullptr;
	}

	void* const View = mmap(nullptr, static_cast<size_t>(Size), PROT_READ | PROT_WRITE, MAP_SHARED,
		static_cast<int>(File.Handle), static_cast<off_t>(FileOffset));
	return View == MAP_FAILED ? nullptr : static_cast<uint8_t*>(View);
}

void UnmapView(uint8_t* View, uint64_t Size)
{
	munmap(View, static_cast<size_t>(Size));
}

void FlushView(uint8_t* View, uint64_t Size)
{
	msync(View, static_cast<size_t>(Size), MS_SYNC);
}

void ReleaseBitmapPages(uint8_t* Start, uint64_t Size)
{
	// Nothing reads the array once the bias points past it, so its pages are
	// handed back. They are a private mapping of the image, so what returns on a
	// later touch is the 0xFF the linker wrote, which is what an unmarked flag
	// holds anyway. compiler-rt does the same in lprofReleaseMemoryPagesToOS.
	const uint64_t PageSize = GetPageSize();
	const uintptr_t Address = reinterpret_cast<uintptr_t>(Start);
	const uintptr_t Begin = AlignUp(Address, PageSize);
	const uintptr_t End = AlignDown(Address + Size, PageSize);
	if (Begin < End)
	{
		madvise(reinterpret_cast<void*>(Begin), static_cast<size_t>(End - Begin), MADV_DONTNEED);
	}
}

void InstallForkHandlers(void (*Prepare)(), void (*Parent)(), void (*Child)())
{
	pthread_atfork(Prepare, Parent, Child);
}

}  // namespace AutoRTFM::Coverage

#endif  // AUTORTFM_COVERAGE
