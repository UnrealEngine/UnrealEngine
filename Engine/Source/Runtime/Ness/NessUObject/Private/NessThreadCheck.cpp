// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "NessThreadCheck.h"

#if NESS_THREAD_CHECKS

#include "NessLog.h"
#include "Containers/Array.h"
#include "Containers/UnrealString.h"
#include "CoreGlobals.h"
#include "HAL/PlatformProcess.h"
#include "HAL/PlatformStackWalk.h"
#include "HAL/PlatformTLS.h"
#include "Logging/LogMacros.h"
#include "Logging/StructuredLog.h"
#include "Misc/CommandLine.h"
#include "Misc/OutputDeviceRedirector.h"
#include "Misc/Parse.h"
#include "Misc/ScopeLock.h"
#include "Containers/Set.h"

#include <atomic>

namespace Ness::UE::ThreadCheck
{

// Lock-free state of one guarded resource. Enters are seq_cst so a reader and
// a writer can't miss each other.
struct FProbe
{
	explicit constexpr FProbe(const ANSICHAR* InName) : Name(InName) {}

	const ANSICHAR*					Name;
	std::atomic<uint32>				Writer{0};			// Thread id, 0 if none
	std::atomic<const FSite*>		WriterSite{nullptr};
	std::atomic<int32>				Readers{0};

	// Names a reader in failure messages. Overflow readers stay unnamed.
	static constexpr int32			NumReaderSlots = 16;
	std::atomic<uint32>				ReaderThreads[NumReaderSlots] = {};
	std::atomic<const FSite*>		ReaderSites[NumReaderSlots] = {};
};

static constinit FProbe GUEProbe{"GUE"};
static constinit FProbe GPendingProbe{"PendingDataDefinedTypes"};

enum class ERegion : uint8 { None, Read, Write };

// This thread's open GUEProbe region
static thread_local ERegion			TlsRegion = ERegion::None;
static thread_local const FSite*		TlsRegionSite = nullptr;
static std::atomic<bool>			GArmed{false};

static const TCHAR* LexToString(ERegion Region)
{
	switch (Region)
	{
	case ERegion::Read:		return TEXT("reading");
	case ERegion::Write:	return TEXT("writing");
	default:				return TEXT("outside any region");
	}
}

static const ANSICHAR* GetFunction(const FSite* Site)
{
	return Site ? Site->Function : "<unknown>";
}

static int32 GetLine(const FSite* Site)
{
	return Site ? Site->Line : 0;
}

// -1 defers to -NessThreadCheckContinue
static std::atomic<int8> GContinueOverride{-1};

// Distinct reports by kind
static std::atomic<uint32> GNumContention{0};
static std::atomic<uint32> GNumNesting{0};
static std::atomic<uint32> GNumUnguarded{0};

// In continue mode contending probes wait for each other
bool IsContinueMode()
{
	const int8 Override = GContinueOverride.load(std::memory_order_relaxed);
	if (Override >= 0)
	{
		return Override != 0;
	}
	static const bool bContinue = FParse::Param(FCommandLine::Get(), TEXT("NessThreadCheckContinue"));
	return bContinue;
}

void SetContinueMode(bool bContinue)
{
	GContinueOverride.store(bContinue ? 1 : 0, std::memory_order_relaxed);
}

FReportCounts GetReportCounts()
{
	return FReportCounts
	{
		.Contention	= GNumContention.load(std::memory_order_relaxed),
		.Nesting	= GNumNesting.load(std::memory_order_relaxed),
		.Unguarded	= GNumUnguarded.load(std::memory_order_relaxed),
	};
}

// Keys start with C(ontention), N(esting) or U(nguarded)
static void CountReport(const FString& Key)
{
	const TCHAR Kind = Key.IsEmpty() ? TEXT('\0') : Key[0];
	std::atomic<uint32>& Counter = Kind == TEXT('C') ? GNumContention : Kind == TEXT('N') ? GNumNesting : GNumUnguarded;
	Counter.fetch_add(1, std::memory_order_relaxed);
}

// Writes to GLog directly as commandlets often silence log categories
static FORCENOINLINE void Fail(const FString& Message, const FString& Key)
{
	const bool bContinue = IsContinueMode();
	if (bContinue)
	{
		static FCriticalSection ReportedLock;
		static TSet<FString> Reported;
		FScopeLock ScopeLock(&ReportedLock);
		bool bAlreadyReported = false;
		Reported.Add(Key, &bAlreadyReported);
		if (bAlreadyReported)
		{
			return;
		}
	}
	CountReport(Key);

	if (GLog)
	{
		TArray<ANSICHAR> Stack;
		Stack.SetNumZeroed(16 * 1024);
		FPlatformStackWalk::StackWalkAndDump(Stack.GetData(), Stack.Num(), /*IgnoreCount*/ 2);

		GLog->Serialize(*Message, ELogVerbosity::Error, LogNessUObject.GetCategoryName());
		GLog->Serialize(*FString::Printf(TEXT("Callstack:\n%hs"), Stack.GetData()), ELogVerbosity::Error, LogNessUObject.GetCategoryName());
		GLog->Flush();
	}
	if (!bContinue)
	{
		UE_LOGFMT(LogNessUObject, Fatal, "{Message}", Message);
	}
}

static FORCENOINLINE void FailContention(const FProbe& Probe, const TCHAR* What, const FSite& Site, uint32 OtherThread, const TCHAR* OtherWhat, const FSite* OtherSite)
{

	const uint32 Me = FPlatformTLS::GetCurrentThreadId();
	const FString Other = OtherThread == 0 ? FString(TEXT("an untracked thread")) : FString::Printf(TEXT("thread %u"), OtherThread);
	Fail(FString::Printf(TEXT("Ness contention on %hs: %s at %hs:%d (thread %u) while %s is %s at %hs:%d"),
			Probe.Name, What, Site.Function, Site.Line, Me, *Other, OtherWhat, GetFunction(OtherSite), GetLine(OtherSite)),
		FString::Printf(TEXT("C|%hs|%s|%hs:%d|%s|%hs:%d"), Probe.Name, What, Site.Function, Site.Line, OtherWhat, GetFunction(OtherSite), GetLine(OtherSite)));
}

static FORCENOINLINE void FailNesting(const FProbe& Probe, const TCHAR* What, const FSite& Site)
{
	// This thread's GUE region or the exclusive probe it holds
	const bool bOwnRegion = &Probe == &GUEProbe && TlsRegion != ERegion::None;
	const FSite* OpenSite = bOwnRegion ? TlsRegionSite : Probe.WriterSite.load(std::memory_order_relaxed);
	const TCHAR* OpenWhat = bOwnRegion ? LexToString(TlsRegion) : TEXT("holding it exclusively");
	Fail(FString::Printf(TEXT("Ness nested region on %hs: %s at %hs:%d (thread %u) while this thread is already %s, opened at %hs:%d"),
			Probe.Name, What, Site.Function, Site.Line, FPlatformTLS::GetCurrentThreadId(), OpenWhat, GetFunction(OpenSite), GetLine(OpenSite)),
		FString::Printf(TEXT("N|%hs|%s|%hs:%d|%s|%hs:%d"), Probe.Name, What, Site.Function, Site.Line, OpenWhat, GetFunction(OpenSite), GetLine(OpenSite)));
}

static FORCENOINLINE void FailUnguarded(const FProbe& Probe, const TCHAR* Requirement, const FSite& Site)
{
	const TCHAR* Current = LexToString(TlsRegion);
	Fail(FString::Printf(TEXT("Ness unguarded access to %hs: %hs:%d (thread %u) requires %s but this thread is %s"),
			Probe.Name, Site.Function, Site.Line, FPlatformTLS::GetCurrentThreadId(), Requirement, Current),
		FString::Printf(TEXT("U|%hs|%hs:%d|%s|%s"), Probe.Name, Site.Function, Site.Line, Requirement, Current));
}

// Names a reader other than the caller, if any has a slot
static void FindReader(const FProbe& Probe, uint32 Me, uint32& OutReader, const FSite*& OutSite)
{
	for (int32 Idx = 0; Idx < FProbe::NumReaderSlots; ++Idx)
	{
		const uint32 Thread = Probe.ReaderThreads[Idx].load(std::memory_order_seq_cst);
		if (Thread != 0 && Thread != Me)
		{
			OutReader = Thread;
			OutSite = Probe.ReaderSites[Idx].load(std::memory_order_relaxed);
			return;
		}
	}
}

// Takes the writer slot and checks for readers. Returns false if nested.
static bool EnterWrite(FProbe& Probe, const FSite& Site, const TCHAR* What)
{
	const uint32 Me = FPlatformTLS::GetCurrentThreadId();
	uint32 Expected = 0;
	while (!Probe.Writer.compare_exchange_strong(Expected, Me, std::memory_order_seq_cst))
	{
		if (Expected == Me)
		{
			FailNesting(Probe, What, Site);
			return false;
		}
		FailContention(Probe, What, Site, Expected, TEXT("writing"), Probe.WriterSite.load(std::memory_order_relaxed));
		while (Probe.Writer.load(std::memory_order_acquire) != 0)
		{
			FPlatformProcess::YieldThread();
		}
		Expected = 0;
	}
	Probe.WriterSite.store(&Site, std::memory_order_relaxed);

	if (Probe.Readers.load(std::memory_order_seq_cst) != 0)
	{
		uint32 Reader = 0;
		const FSite* ReaderSite = nullptr;
		FindReader(Probe, Me, Reader, ReaderSite);
		FailContention(Probe, What, Site, Reader, TEXT("reading"), ReaderSite);
		while (Probe.Readers.load(std::memory_order_acquire) != 0)
		{
			FPlatformProcess::YieldThread();
		}
	}
	return true;
}

static void ExitWrite(FProbe& Probe)
{
	Probe.WriterSite.store(nullptr, std::memory_order_relaxed);
	Probe.Writer.store(0, std::memory_order_release);
}

////////////////////////////////////////////////////////////////////////////////////////////////

FReadScope::FReadScope(const FSite& Site)
{
	FProbe& Probe = GUEProbe;
	if (TlsRegion != ERegion::None)
	{
		FailNesting(Probe, TEXT("entering a read region"), Site);
		return;
	}

	const uint32 Me = FPlatformTLS::GetCurrentThreadId();
	// Claimed before counting so a writer can name this reader
	for (int32 Idx = 0; Idx < FProbe::NumReaderSlots; ++Idx)
	{
		uint32 Free = 0;
		if (Probe.ReaderThreads[Idx].compare_exchange_strong(Free, Me, std::memory_order_seq_cst))
		{
			Probe.ReaderSites[Idx].store(&Site, std::memory_order_relaxed);
			ReaderSlot = static_cast<int8>(Idx);
			break;
		}
	}
	for (;;)
	{
		Probe.Readers.fetch_add(1, std::memory_order_seq_cst);

		const uint32 Writer = Probe.Writer.load(std::memory_order_seq_cst);
		if (Writer == 0 || Writer == Me)
		{
			break;
		}
		FailContention(Probe, TEXT("entering a read region"), Site, Writer, TEXT("writing"), Probe.WriterSite.load(std::memory_order_relaxed));
		Probe.Readers.fetch_sub(1, std::memory_order_release);
		while (Probe.Writer.load(std::memory_order_acquire) != 0)
		{
			FPlatformProcess::YieldThread();
		}
	}

	bEntered = true;
	TlsRegion = ERegion::Read;
	TlsRegionSite = &Site;
}

FReadScope::~FReadScope()
{
	if (!bEntered)
	{
		return;
	}
	FProbe& Probe = GUEProbe;
	TlsRegion = ERegion::None;
	TlsRegionSite = nullptr;
	// Cleared before uncounting so a writer never names a departed reader
	if (ReaderSlot >= 0)
	{
		Probe.ReaderSites[ReaderSlot].store(nullptr, std::memory_order_relaxed);
		Probe.ReaderThreads[ReaderSlot].store(0, std::memory_order_seq_cst);
	}
	Probe.Readers.fetch_sub(1, std::memory_order_release);
}

FWriteScope::FWriteScope(const FSite& Site)
{
	if (TlsRegion != ERegion::None)
	{
		FailNesting(GUEProbe, TEXT("entering a write region"), Site);
		return;
	}
	bEntered = EnterWrite(GUEProbe, Site, TEXT("entering a write region"));
	if (bEntered)
	{
		TlsRegion = ERegion::Write;
		TlsRegionSite = &Site;
	}
}

FWriteScope::~FWriteScope()
{
	if (bEntered)
	{
		TlsRegion = ERegion::None;
		TlsRegionSite = nullptr;
		ExitWrite(GUEProbe);
	}
}

FPendingScope::FPendingScope(const FSite& Site)
{
	bEntered = EnterWrite(GPendingProbe, Site, TEXT("entering an exclusive region"));
}

FPendingScope::~FPendingScope()
{
	if (bEntered)
	{
		ExitWrite(GPendingProbe);
	}
}

////////////////////////////////////////////////////////////////////////////////////////////////

void Arm(bool bArmed)
{
	GArmed.store(bArmed, std::memory_order_relaxed);
}

void AssertReading(const FSite& Site)
{
	if (GArmed.load(std::memory_order_relaxed) && TlsRegion < ERegion::Read)
	{
		FailUnguarded(GUEProbe, TEXT("a read or write region"), Site);
	}
}

void AssertWriting(const FSite& Site)
{
	if (GArmed.load(std::memory_order_relaxed) && TlsRegion < ERegion::Write)
	{
		FailUnguarded(GUEProbe, TEXT("a write region"), Site);
	}
}

void AssertUnlocked(const FSite& Site)
{
	if (TlsRegion != ERegion::None)
	{
		FailUnguarded(GUEProbe, TEXT("no open region"), Site);
	}
}
} // namespace Ness::UE::ThreadCheck

#endif // NESS_THREAD_CHECKS
