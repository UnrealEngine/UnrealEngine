// Copyright Epic Games, Inc. All Rights Reserved.

// Reports a crash that happens before main installs the test program's crash
// handler.
//
// A program that faults while the dynamic loader is still running the shared
// libraries' constructors, or early in main, has no crash handler of its own yet.
// It dies with nothing in its output but its exit status, and in a build without
// debug information there is no symbol to look up either. This file installs a
// minimal handler from the executable's .preinit_array, which the dynamic loader
// runs before the constructors of any shared library. The handler writes the
// signal, the program counter and the faulting address to stderr, each with the
// image that holds it and the llvm-symbolizer command that names its function
// given the same binaries, and then lists the executable mappings, so that the
// report shows which images had been loaded.
//
// The handler stays installed only until main installs the crash handler of
// AutoRTFM::Testing::PrintCallstackOnCrash, which replaces it. It uses
// async-signal-safe functions alone, because it runs in a process that may have
// crashed anywhere, including inside the C library. Once it has written its
// report it resets the signal to its default action and lets it end the process,
// so the exit status and any core dump are the same as if the handler had never
// run.
//
// Setting AUTORTFM_TESTS_EARLY_CRASH=1 makes the program crash on purpose right
// after the handler is installed. Dev.py uses this to check the report (see
// AutoRTFMEarlyCrashReportTask in
// Sandbox/SolarisTestbed/Build/BatchFiles/lib/autortfm.py).

#include "HAL/Platform.h"

#if PLATFORM_LINUX

#include "AutoRTFM.h"

#include <fcntl.h>
#include <link.h>
#include <signal.h>
#include <stdint.h>
#include <sys/resource.h>
#include <ucontext.h>
#include <unistd.h>

namespace AutoRTFMTestsEarlyCrashReport
{

// The signals that a fault raises.
constexpr int GSignals[] = { SIGSEGV, SIGBUS, SIGILL, SIGFPE };

// The handler runs on a stack of its own, so that it can still report a stack
// overflow.
alignas(16) char GAlternateStack[64 * 1024];

// Scratch space for reading /proc/self/maps. The handler runs at most once (see
// Install), so the buffers are static rather than on the alternate stack.
char GChunk[4096];
char GLine[1024];
char GImagePath[1024];

AUTORTFM_DISABLE size_t Length(const char* Text)
{
	size_t Size = 0;
	while (Text[Size] != '\0')
	{
		++Size;
	}
	return Size;
}

AUTORTFM_DISABLE void Write(const char* Text, size_t Size)
{
	while (Size > 0)
	{
		const ssize_t Written = write(STDERR_FILENO, Text, Size);
		if (Written <= 0)
		{
			return;
		}
		Text += Written;
		Size -= static_cast<size_t>(Written);
	}
}

AUTORTFM_DISABLE void Write(const char* Text)
{
	Write(Text, Length(Text));
}

AUTORTFM_DISABLE void WriteHex(uintptr_t Value)
{
	char Buffer[2 + 2 * sizeof(uintptr_t)];
	Buffer[0] = '0';
	Buffer[1] = 'x';
	for (size_t Digit = 0; Digit < 2 * sizeof(uintptr_t); ++Digit)
	{
		const unsigned Shift = static_cast<unsigned>(4 * (2 * sizeof(uintptr_t) - 1 - Digit));
		Buffer[2 + Digit] = "0123456789abcdef"[(Value >> Shift) & 0xf];
	}
	Write(Buffer, sizeof(Buffer));
}

AUTORTFM_DISABLE void WriteDecimal(int Value)
{
	char Buffer[16];
	size_t Start = sizeof(Buffer);
	const bool bNegative = Value < 0;
	unsigned Magnitude = bNegative ? 0u - static_cast<unsigned>(Value) : static_cast<unsigned>(Value);
	do
	{
		Buffer[--Start] = static_cast<char>('0' + Magnitude % 10);
		Magnitude /= 10;
	} while (Magnitude != 0);
	if (bNegative)
	{
		Buffer[--Start] = '-';
	}
	Write(Buffer + Start, sizeof(Buffer) - Start);
}

AUTORTFM_DISABLE const char* SignalName(int Signal)
{
	switch (Signal)
	{
		case SIGSEGV: return "SIGSEGV";
		case SIGBUS: return "SIGBUS";
		case SIGILL: return "SIGILL";
		case SIGFPE: return "SIGFPE";
		default: return "signal";
	}
}

// One line of /proc/self/maps, which reads
// "start-end perms offset major:minor inode path", with the path optional.
struct FMapping
{
	uintptr_t Start = 0;
	uintptr_t End = 0;
	uintptr_t Offset = 0;
	bool bExecutable = false;
	const char* Path = nullptr;
	size_t PathSize = 0;
};

AUTORTFM_DISABLE bool ParseHex(const char*& Cursor, const char* End, uintptr_t& Value)
{
	Value = 0;
	const char* const First = Cursor;
	for (; Cursor < End; ++Cursor)
	{
		const char C = *Cursor;
		unsigned Digit;
		if (C >= '0' && C <= '9')
		{
			Digit = static_cast<unsigned>(C - '0');
		}
		else if (C >= 'a' && C <= 'f')
		{
			Digit = static_cast<unsigned>(C - 'a' + 10);
		}
		else
		{
			break;
		}
		Value = (Value << 4) | Digit;
	}
	return Cursor != First;
}

AUTORTFM_DISABLE void SkipField(const char*& Cursor, const char* End)
{
	while (Cursor < End && *Cursor != ' ')
	{
		++Cursor;
	}
	while (Cursor < End && *Cursor == ' ')
	{
		++Cursor;
	}
}

AUTORTFM_DISABLE bool ParseMapping(const char* Line, size_t Size, FMapping& Mapping)
{
	const char* Cursor = Line;
	const char* const End = Line + Size;
	if (!ParseHex(Cursor, End, Mapping.Start) || Cursor >= End || *Cursor++ != '-' || !ParseHex(Cursor, End, Mapping.End))
	{
		return false;
	}
	SkipField(Cursor, End);
	Mapping.bExecutable = End - Cursor > 2 && Cursor[2] == 'x';
	SkipField(Cursor, End);
	if (!ParseHex(Cursor, End, Mapping.Offset))
	{
		return false;
	}
	SkipField(Cursor, End);  // the offset's terminator
	SkipField(Cursor, End);  // device
	SkipField(Cursor, End);  // inode
	Mapping.Path = Cursor;
	Mapping.PathSize = static_cast<size_t>(End - Cursor);
	return true;
}

// Calls Visit with each line of /proc/self/maps, and returns false when the file
// cannot be read. A line longer than the buffer is cut short, which only ever
// loses the end of its path.
template<typename FVisit>
AUTORTFM_DISABLE bool ForEachMapping(FVisit&& Visit)
{
	const int File = open("/proc/self/maps", O_RDONLY | O_CLOEXEC);
	if (File < 0)
	{
		return false;
	}
	size_t Used = 0;
	for (;;)
	{
		const ssize_t Read = read(File, GChunk, sizeof(GChunk));
		if (Read <= 0)
		{
			break;
		}
		for (ssize_t Index = 0; Index < Read; ++Index)
		{
			const char C = GChunk[Index];
			if (C == '\n')
			{
				Visit(GLine, Used);
				Used = 0;
			}
			else if (Used < sizeof(GLine))
			{
				GLine[Used++] = C;
			}
		}
	}
	if (Used > 0)
	{
		Visit(GLine, Used);
	}
	close(File);
	return true;
}

AUTORTFM_DISABLE bool SamePath(const char* A, size_t ASize, const char* B, size_t BSize)
{
	if (ASize != BSize)
	{
		return false;
	}
	for (size_t Index = 0; Index < ASize; ++Index)
	{
		if (A[Index] != B[Index])
		{
			return false;
		}
	}
	return true;
}

// Returns the virtual address at which an image's ELF file asks for its first
// byte to be loaded, which is zero for a shared library or a position
// independent executable, and the fixed load address of any other executable.
// The ELF header and the program headers are in the image's first page, which
// is mapped at Base, so they are read from memory rather than from the file.
AUTORTFM_DISABLE bool FirstSegmentAddress(uintptr_t Base, uintptr_t& Address)
{
	const ElfW(Ehdr)* const Header = reinterpret_cast<const ElfW(Ehdr)*>(Base);
	if (Header->e_ident[EI_MAG0] != ELFMAG0 || Header->e_ident[EI_MAG1] != ELFMAG1
		|| Header->e_ident[EI_MAG2] != ELFMAG2 || Header->e_ident[EI_MAG3] != ELFMAG3)
	{
		return false;
	}
	const ElfW(Phdr)* const Segments = reinterpret_cast<const ElfW(Phdr)*>(Base + Header->e_phoff);
	for (ElfW(Half) Index = 0; Index < Header->e_phnum; ++Index)
	{
		if (Segments[Index].p_type == PT_LOAD && Segments[Index].p_offset == 0)
		{
			Address = static_cast<uintptr_t>(Segments[Index].p_vaddr);
			return true;
		}
	}
	return false;
}

// Writes Address as the image that holds it, and the address within that image
// that a symbolizer looks up, which is where the image's ELF file places it.
AUTORTFM_DISABLE void WriteLocation(const char* Label, uintptr_t Address)
{
	Write(Label);
	WriteHex(Address);

	size_t PathSize = 0;
	bool bFound = false;
	const bool bRead = ForEachMapping([&](const char* Line, size_t Size)
	{
		FMapping Mapping;
		if (!bFound && ParseMapping(Line, Size, Mapping) && Address >= Mapping.Start && Address < Mapping.End)
		{
			bFound = true;
			PathSize = Mapping.PathSize < sizeof(GImagePath) ? Mapping.PathSize : sizeof(GImagePath);
			for (size_t Index = 0; Index < PathSize; ++Index)
			{
				GImagePath[Index] = Mapping.Path[Index];
			}
		}
	});
	if (!bRead)
	{
		Write(" (/proc/self/maps could not be read)\n");
		return;
	}
	if (!bFound)
	{
		Write(" (not in any mapping)\n");
		return;
	}
	if (PathSize == 0)
	{
		Write(" (in an anonymous mapping)\n");
		return;
	}

	// An image's load address is the start of its mapping at file offset zero.
	uintptr_t Base = 0;
	bool bHaveBase = false;
	ForEachMapping([&](const char* Line, size_t Size)
	{
		FMapping Mapping;
		if (!bHaveBase && ParseMapping(Line, Size, Mapping) && Mapping.Offset == 0
			&& SamePath(Mapping.Path, Mapping.PathSize, GImagePath, PathSize))
		{
			bHaveBase = true;
			Base = Mapping.Start;
		}
	});

	Write(" in ");
	Write(GImagePath, PathSize);
	uintptr_t FirstSegment = 0;
	if (bHaveBase && FirstSegmentAddress(Base, FirstSegment))
	{
		Write(" (llvm-symbolizer --obj=");
		Write(GImagePath, PathSize);
		Write(" ");
		WriteHex(Address - Base + FirstSegment);
		Write(")");
	}
	Write("\n");
}

AUTORTFM_DISABLE uintptr_t ProgramCounter(const void* Context)
{
	const ucontext_t* const UContext = static_cast<const ucontext_t*>(Context);
#if defined(__x86_64__)
	return static_cast<uintptr_t>(UContext->uc_mcontext.gregs[REG_RIP]);
#elif defined(__aarch64__)
	return static_cast<uintptr_t>(UContext->uc_mcontext.pc);
#else
	(void)UContext;
	return 0;
#endif
}

AUTORTFM_DISABLE void Handler(int Signal, siginfo_t* Info, void* Context)
{
	Write("=== AutoRTFMTests crashed before main installed its crash handler ===\n");
	Write("Signal: ");
	Write(SignalName(Signal));
	Write(" (");
	WriteDecimal(Signal);
	Write("), code ");
	WriteDecimal(Info->si_code);
	Write("\n");
	WriteLocation("Program counter: ", ProgramCounter(Context));
	WriteLocation("Fault address: ", reinterpret_cast<uintptr_t>(Info->si_addr));

	Write("Executable mappings:\n");
	ForEachMapping([](const char* Line, size_t Size)
	{
		FMapping Mapping;
		if (ParseMapping(Line, Size, Mapping) && Mapping.bExecutable)
		{
			Write("  ");
			Write(Line, Size);
			Write("\n");
		}
	});
	Write("=== End of early crash report ===\n");

	// The action was reset to the default when the handler was entered. A fault
	// happens again as soon as the handler returns, and this time it ends the
	// process. A signal that was sent rather than caused by a fault would not
	// recur, so it is raised again. It stays blocked until the handler returns.
	if (Info->si_code <= 0)
	{
		raise(Signal);
	}
}

AUTORTFM_DISABLE bool ShouldCrashOnPurpose(char** Environment)
{
	static constexpr char Variable[] = "AUTORTFM_TESTS_EARLY_CRASH=1";
	for (char** Entry = Environment; Entry && *Entry; ++Entry)
	{
		if (SamePath(*Entry, Length(*Entry), Variable, sizeof(Variable) - 1))
		{
			return true;
		}
	}
	return false;
}

AUTORTFM_DISABLE void Install(int, char**, char** Environment)
{
	stack_t AlternateStack = {};
	AlternateStack.ss_sp = GAlternateStack;
	AlternateStack.ss_size = sizeof(GAlternateStack);
	sigaltstack(&AlternateStack, nullptr);

	// Every fault signal is blocked while the handler runs, so that a fault inside
	// the handler ends the process rather than running the handler again over its
	// own buffers.
	struct sigaction Action = {};
	sigemptyset(&Action.sa_mask);
	for (const int Signal : GSignals)
	{
		sigaddset(&Action.sa_mask, Signal);
	}
	Action.sa_flags = SA_SIGINFO | SA_ONSTACK | SA_RESETHAND;
	Action.sa_sigaction = &Handler;
	for (const int Signal : GSignals)
	{
		sigaction(Signal, &Action, nullptr);
	}

	if (ShouldCrashOnPurpose(Environment))
	{
		// A crash made on purpose has nothing to debug, so it leaves no core dump.
		const struct rlimit NoCore = {};
		setrlimit(RLIMIT_CORE, &NoCore);

		// Read through a volatile pointer, so that the compiler cannot see that it
		// is null and replace the store with a trap.
		int* volatile Null = nullptr;
		*Null = 0;
	}
}

// The dynamic loader calls the functions in an executable's .preinit_array, with
// the program's arguments and environment, before it runs the constructors of
// any shared library. The section only has an effect in an executable, which
// is where a program's own module is linked.
__attribute__((section(".preinit_array"), used))
void (*const GInstall)(int, char**, char**) = &Install;

}  // namespace AutoRTFMTestsEarlyCrashReport

#endif  // PLATFORM_LINUX
