// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

// Reports a crash that happens before main installs the test program's crash
// handler.
//
// A program that faults while the dynamic loader is still running the shared
// libraries' constructors, or early in main, has no crash handler of its own yet.
// It dies with nothing in its output but its exit status, and in a build without
// debug information there is no symbol to look up either. This file installs a
// minimal handler from the executable's .preinit_array, which the dynamic loader
// runs before the constructors of any shared library. The handler writes the
// signal, the program counter, the faulting address, the registers and a
// backtrace to stderr, and then lists the executable mappings, so that the report
// shows which images had been loaded. Each address is written with the image that
// holds it and the llvm-symbolizer command that names its function given the same
// binaries. Dev.py looks for those commands in the output of a process that a
// signal killed, runs them, and keeps a copy of each image they name, because a
// build is not reproducible and the binaries are gone once the job ends.
//
// The handler stays installed only until main installs the crash handler of
// AutoRTFM::Testing::PrintCallstackOnCrash, which replaces it. Apart from the
// backtrace, it uses async-signal-safe functions alone, because it runs in a
// process that may have crashed anywhere, including inside the C library. The
// backtrace comes from the unwinder in libgcc_s, which POSIX does not promise is
// safe in a signal handler, so it is taken last, and an alarm ends the process if
// the unwinder never returns. Once it has written its report the handler resets
// the signal to its default action and lets it end the process, so the exit
// status is the same as if the handler had never run.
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
#include <unwind.h>

namespace AutoRTFMTestsEarlyCrashReport
{

// The signals that a fault raises.
constexpr int GSignals[] = { SIGSEGV, SIGBUS, SIGILL, SIGFPE };

// The most frames the backtrace reports.
constexpr int GMaxFrames = 64;

// How long the unwinder is given before the alarm ends the process.
constexpr unsigned GBacktraceTimeoutSeconds = 10;

// The handler runs on a stack of its own, so that it can still report a stack
// overflow.
alignas(16) char GAlternateStack[64 * 1024];

// Scratch space for reading /proc/self/maps. The handler runs at most once (see
// Install), so the buffers are static rather than on the alternate stack.
char GChunk[4096];
char GLine[1024];
char GImagePath[1024];

// The backtrace, filled in by CollectFrame. A frame whose address is a return
// address is looked up one byte earlier, inside the call that it returns from.
uintptr_t GFrames[GMaxFrames];
bool GFrameIsReturnAddress[GMaxFrames];
int GFrameCount = 0;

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
// that a symbolizer looks up, which is where the image's ELF file places it. A
// return address is looked up one byte earlier, so that the symbolizer names the
// call rather than whatever follows it.
AUTORTFM_DISABLE void WriteLocation(const char* Label, uintptr_t Address, bool bReturnAddress = false)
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
		WriteHex(Address - Base + FirstSegment - (bReturnAddress ? 1 : 0));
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

AUTORTFM_DISABLE void WriteRegister(const char* Name, uintptr_t Value)
{
	Write("  ");
	Write(Name);
	Write(" ");
	WriteHex(Value);
}

// Writes the general purpose registers at the fault, four to a line. A general
// protection fault reports no faulting address, and then the registers are what
// shows which pointer was bad.
AUTORTFM_DISABLE void WriteRegisters(const void* Context)
{
	const ucontext_t* const UContext = static_cast<const ucontext_t*>(Context);
	int Column = 0;
	auto Next = [&Column]()
	{
		if (++Column == 4)
		{
			Write("\n");
			Column = 0;
		}
	};
	Write("Registers:\n");
#if defined(__x86_64__)
	struct FRegister
	{
		const char* Name;
		int Index;
	};
	static constexpr FRegister Registers[] =
	{
		{ "rax", REG_RAX }, { "rbx", REG_RBX }, { "rcx", REG_RCX }, { "rdx", REG_RDX },
		{ "rsi", REG_RSI }, { "rdi", REG_RDI }, { "rbp", REG_RBP }, { "rsp", REG_RSP },
		{ "r8 ", REG_R8 }, { "r9 ", REG_R9 }, { "r10", REG_R10 }, { "r11", REG_R11 },
		{ "r12", REG_R12 }, { "r13", REG_R13 }, { "r14", REG_R14 }, { "r15", REG_R15 },
		{ "rip", REG_RIP }, { "efl", REG_EFL },
	};
	for (const FRegister& Register : Registers)
	{
		WriteRegister(Register.Name, static_cast<uintptr_t>(UContext->uc_mcontext.gregs[Register.Index]));
		Next();
	}
#elif defined(__aarch64__)
	static constexpr const char* Names[31] =
	{
		"x0 ", "x1 ", "x2 ", "x3 ", "x4 ", "x5 ", "x6 ", "x7 ", "x8 ", "x9 ", "x10", "x11", "x12", "x13", "x14", "x15",
		"x16", "x17", "x18", "x19", "x20", "x21", "x22", "x23", "x24", "x25", "x26", "x27", "x28", "x29", "x30",
	};
	for (int Index = 0; Index < 31; ++Index)
	{
		WriteRegister(Names[Index], static_cast<uintptr_t>(UContext->uc_mcontext.regs[Index]));
		Next();
	}
	WriteRegister("sp ", static_cast<uintptr_t>(UContext->uc_mcontext.sp));
	Next();
	WriteRegister("pc ", static_cast<uintptr_t>(UContext->uc_mcontext.pc));
	Next();
#else
	(void)UContext;
	(void)Next;
#endif
	if (Column != 0)
	{
		Write("\n");
	}
}

AUTORTFM_DISABLE _Unwind_Reason_Code CollectFrame(_Unwind_Context* Context, void*)
{
	if (GFrameCount == GMaxFrames)
	{
		return _URC_END_OF_STACK;
	}
	int bBeforeInstruction = 0;
	const uintptr_t Address = static_cast<uintptr_t>(_Unwind_GetIPInfo(Context, &bBeforeInstruction));
	if (Address == 0)
	{
		return _URC_END_OF_STACK;
	}
	GFrames[GFrameCount] = Address;
	GFrameIsReturnAddress[GFrameCount] = bBeforeInstruction == 0;
	++GFrameCount;
	return _URC_NO_REASON;
}

// Writes the backtrace from the faulting instruction outwards. The unwinder
// starts in this handler and reaches the interrupted code through the signal
// frame, so the frames before the one at the program counter are the handler's
// own and are left out. If no frame is at the program counter, which happens when
// the unwinder cannot get through the signal frame, every frame is written.
AUTORTFM_DISABLE void WriteBacktrace(uintptr_t FaultingInstruction)
{
	Write("Backtrace:\n");

	// SIGALRM is not handled, so if the unwinder never returns, the alarm ends the
	// process with the report written up to this point.
	alarm(GBacktraceTimeoutSeconds);
	_Unwind_Backtrace(&CollectFrame, nullptr);
	alarm(0);

	int First = 0;
	for (int Index = 0; Index < GFrameCount; ++Index)
	{
		if (GFrames[Index] == FaultingInstruction)
		{
			First = Index;
			break;
		}
	}
	if (First == GFrameCount)
	{
		Write("  (the unwinder found no frames)\n");
		return;
	}
	for (int Index = First; Index < GFrameCount; ++Index)
	{
		Write("  #");
		WriteDecimal(Index - First);
		WriteLocation(" ", GFrames[Index], GFrameIsReturnAddress[Index]);
	}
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
	const uintptr_t FaultingInstruction = ProgramCounter(Context);
	WriteLocation("Program counter: ", FaultingInstruction);
	WriteLocation("Fault address: ", reinterpret_cast<uintptr_t>(Info->si_addr));
	WriteRegisters(Context);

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
	WriteBacktrace(FaultingInstruction);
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
