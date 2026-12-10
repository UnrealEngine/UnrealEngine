// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "VerseVM/VVMDiagnostic.h"
#include "VerseVM/Inline/VVMContextImplInline.h"
#include "VerseVM/VVMCVars.h"
#include "VerseVM/VVMContext.h"
#include "VerseVM/VVMFrame.h"
#include "VerseVM/VVMNativeProcedure.h"
#include "VerseVM/VVMUniqueString.h"

namespace Verse
{
FString FDiagnosticLocus::ToString() const
{
	if (FilePath.IsEmpty())
	{
		return "Unknown source location.";
	}
	return FString::Printf(TEXT("%s(%d,%d,%d,%d)"),
		*FilePath,
		RowSpan.X,
		ColSpan.X,
		RowSpan.Y,
		ColSpan.Y);
}

bool GetCallstack(TArray<FMethodDiagnosticLocus>& OutDiagnostics, ECallstackOptions Options, const FFrame* StackFrame)
{
	return GetCallstack(
		[&OutDiagnostics](FMethodDiagnosticLocus&& Entry) {
			OutDiagnostics.Emplace(MoveTemp(Entry));
			return EAddDiagnosticResult::Continue;
		},
		Options, StackFrame);
}

bool GetCallstack(FAddDiagnosticEntry&& AddDiagnosticEntry, ECallstackOptions Options, const FFrame* StackFrame)
{
#if WITH_VERSE_VM || defined(__INTELLISENSE__)
	FContext Context = FContext::GetIfRunning();
	if (StackFrame || !Context)
	{
		return false;
	}

	int32 MaxDepth = INT_MAX;
	if (EnumHasAnyFlags(Options, Verse::ECallstackOptions::TruncateStack))
	{
		MaxDepth = Verse::CVarTruncatedCallstackMaxDepth.GetValueOnAnyThread();
	}

	int32 Depth = 0;
	Context.WalkCallstack([&AddDiagnosticEntry, MaxDepth, &Depth](VValue Callee, FOp* PC, VFrame*) {
		VUniqueString* Name = nullptr;
		VUniqueString* FilePath = nullptr;
		const FLocation* Location = nullptr;
		if (VProcedure* Procedure = Callee.DynamicCast<VProcedure>())
		{
			Name = Procedure->Name.Get();
			FilePath = Procedure->FilePath.Get();
			Location = Procedure->GetLocation(*PC);
		}
		else if (VNativeProcedure* NativeProcedure = Callee.DynamicCast<VNativeProcedure>())
		{
			Name = NativeProcedure->Name.Get();
		}

		if (Depth >= MaxDepth)
		{
			return true;
		}

		FMethodDiagnosticLocus Entry;

		if (Location)
		{
			int32 Line = static_cast<int32>(Location->Line);
			Entry.Location.RowSpan = FIntPoint(Line, Line + 1);
			Entry.Location.ColSpan = FIntPoint::NoneValue;
		}

		if (FilePath && FilePath->Num() > 0)
		{
			Entry.Location.FilePath = FString(FilePath->AsStringView());
		}

		if (Name && Name->Num() > 0)
		{
			Entry.FunctionName = FString(Name->AsStringView());
		}
		else if (Entry.Location.FilePath.IsEmpty())
		{
			// If we don't have a name _or_ a location, there's nothing to report.
			// (We could report 'unknown' here if this case ends up mattering.)
			return false;
		}

		switch (AddDiagnosticEntry(MoveTemp(Entry)))
		{
			case EAddDiagnosticResult::Terminate:
				return true;

			case EAddDiagnosticResult::Continue:
				++Depth;
				break;

			case EAddDiagnosticResult::Skipped:
				// This frame should not be counted against the depth limit.
				break;
		}
		return Depth >= MaxDepth;
	});

	return true;
#elif WITH_VERSE_BPVM
	if (!FDiagnosticDelegates::CallstackProvider.IsBound())
	{
		return false;
	}
	return FDiagnosticDelegates::CallstackProvider.Execute(MoveTemp(AddDiagnosticEntry), Options, StackFrame);
#else
	return false;
#endif
}

bool FormatCallstack(FStringBuilderBase& MessageBuilder, const Verse::ECallstackOptions Options, FStringView LinePrefix, const FFrame* StackFrame)
{
#if WITH_VERSE_COMPILER
	::TArray<FMethodDiagnosticLocus> Callstack;

	// Arbitrary size chosen here, last checked the Truncated size was 18
	constexpr int32 StartingAllocation = 32;
	if (EnumHasAnyFlags(Options, Verse::ECallstackOptions::TruncateStack))
	{
		const int32 MaxDepth = Verse::CVarTruncatedCallstackMaxDepth.GetValueOnAnyThread();
		Callstack.Reserve(FMath::Clamp(MaxDepth, 1, StartingAllocation)); // Clamp to not go below one frame or have an excessive amount (will grow if needed)
	}
	else
	{
		Callstack.Reserve(StartingAllocation);
	}

	bool bCallstackAvailable = GetCallstack(Callstack, Options, StackFrame);
	if (bCallstackAvailable)
	{
		MessageBuilder.Appendf(TEXT("%s callstack follows:"), EnumHasAnyFlags(Options, Verse::ECallstackOptions::TruncateStack) ? TEXT("Truncated") : TEXT("Full"));

		for (const FMethodDiagnosticLocus& Frame : Callstack)
		{
			MessageBuilder.AppendChar('\n');
			MessageBuilder.Append(LinePrefix);
			MessageBuilder.Appendf(TEXT("\t%s\t(Source: %s)"), *Frame.FunctionName, *Frame.Location.ToString());
		}

		return true;
	}

	MessageBuilder.Append(TEXT("(Callstack unavailable)"));
#endif // WITH_VERSE_COMPILER

	return false;
}

#if WITH_VERSE_BPVM
FCallstackProvider FDiagnosticDelegates::CallstackProvider;
#endif
} // namespace Verse
