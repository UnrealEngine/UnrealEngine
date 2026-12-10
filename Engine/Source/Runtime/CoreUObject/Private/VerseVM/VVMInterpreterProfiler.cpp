// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "VVMInterpreterProfiler.h"

#if (WITH_VERSE_VM || defined(__INTELLISENSE__)) && WITH_VERSE_VM_SELF_PROFILER

#include "Containers/Array.h"
#include "Containers/ArrayView.h"
#include "Containers/Map.h"
#include "Containers/Utf8String.h"
#include "HAL/PlatformTime.h"
#include "Math/UnrealMathUtility.h"
#include "Misc/AssertionMacros.h"
#include "Misc/CoreDelegates.h"
#include "Misc/StringBuilder.h"
#include "VerseVM/VVMBytecode.h"
#include "VerseVM/VVMLocation.h"
#include "VerseVM/VVMLog.h"
#include "VerseVM/VVMNativeProcedure.h"
#include "VerseVM/VVMProcedure.h"
#include "VerseVM/VVMSamplingProfiler.h"
#include "VerseVM/VVMSamplingProfilerSettings.h"
#include "VerseVM/VVMUniqueString.h"

#include <atomic>

namespace Verse
{
namespace
{
constexpr uint32 OpcodeCount = static_cast<uint32>(EOpcode::OpcodeCount);
constexpr int32 TopSiteRowCount = 25;
constexpr int32 TopOpcodeTransitionRowCount = 30;
constexpr EOpcode ICOpcodes[]{
	EOpcode::NewObjectICClass,
	EOpcode::LoadFieldICOffset,
	EOpcode::LoadFieldICConstant,
	EOpcode::LoadFieldICFunction,
	EOpcode::LoadFieldForCallICFunction,
	EOpcode::LoadFieldICAccessor,
	EOpcode::CreateFieldICValueObjectConstant,
	EOpcode::CreateFieldICValueObjectField,
	EOpcode::CreateFieldICNativeStruct,
	EOpcode::CreateFieldICUObject,
};

AUTORTFM_DISABLE FUtf8String CopyUniqueString(VUniqueString* UniqueString, const UTF8CHAR* Fallback)
{
	if (UniqueString && !UniqueString->AsStringView().IsEmpty())
	{
		return FUtf8String{UniqueString->AsStringView()};
	}

	return FUtf8String{Fallback};
}

AUTORTFM_DISABLE uint32 GetSourceLine(VProcedure& Procedure, uint32 BytecodeOffset)
{
	const FLocation* Location = Procedure.GetLocation(static_cast<int32>(BytecodeOffset));
	return Location ? Location->Line : 0;
}

AUTORTFM_DISABLE FUtf8String RenderSite(
	const FUtf8String& FilePath, uint32 SourceLine, const FUtf8String& ProcedureName, uint32 BytecodeOffset)
{
	if (!FilePath.IsEmpty() && SourceLine != 0)
	{
		return FUtf8String::Printf(
			UTF8TEXT("%s:%u %s@%u"), *FilePath, SourceLine, *ProcedureName, BytecodeOffset);
	}

	return FUtf8String::Printf(UTF8TEXT("%s@%u"), *ProcedureName, BytecodeOffset);
}

AUTORTFM_DISABLE FUtf8String RenderSite(
	const FProcedureRecord& ProcedureRecord, const FSiteRecord& SiteRecord)
{
	return RenderSite(
		ProcedureRecord.FilePath,
		SiteRecord.SourceLine,
		ProcedureRecord.Name,
		SiteRecord.BytecodeOffset);
}

AUTORTFM_DISABLE double Percentage(uint64 Count, uint64 Total)
{
	return Total ? static_cast<double>(Count) * 100.0 / static_cast<double>(Total) : 0.0;
}

AUTORTFM_DISABLE FUtf8String FormatCount(uint64 Count)
{
	return FUtf8String::Printf(UTF8TEXT("%" UINT64_FMT), Count);
}

AUTORTFM_DISABLE FUtf8String FormatPercentage(uint64 Count, uint64 Total, int32 Precision)
{
	return FUtf8String::Printf(UTF8TEXT("%.*f%%"), Precision, Percentage(Count, Total));
}

AUTORTFM_DISABLE FUtf8String FormatOpcode(EOpcode Opcode)
{
	return FUtf8String{ToString(Opcode)};
}

AUTORTFM_DISABLE bool IsStringBefore(const FUtf8String& Left, const FUtf8String& Right)
{
	return Left.Compare(Right, ESearchCase::CaseSensitive) < 0;
}

template <typename RowType>
AUTORTFM_DISABLE bool IsOpcodeBefore(const RowType& Left, const RowType& Right)
{
	return Left.Opcode < Right.Opcode;
}

AUTORTFM_DISABLE void AppendPadding(FUtf8StringBuilderBase& Builder, int32 Count)
{
	for (int32 Index = 0; Index < Count; ++Index)
	{
		Builder.AppendChar(UTF8TEXT(' '));
	}
}

template <typename RowType>
AUTORTFM_DISABLE TArrayView<const RowType> TopRows(const TArray<RowType>& Rows, int32 MaxCount)
{
	return MakeArrayView(Rows.GetData(), FMath::Min(Rows.Num(), MaxCount));
}

template <typename RowType, typename CountGetterType, typename TieBreakType>
AUTORTFM_DISABLE void SortDescending(
	TArray<RowType>& Rows, CountGetterType GetCount, TieBreakType IsTieBefore)
{
	Rows.Sort([&](const auto& Left, const auto& Right) {
		const uint64 LeftCount = GetCount(Left);
		const uint64 RightCount = GetCount(Right);
		if (LeftCount != RightCount)
		{
			return LeftCount > RightCount;
		}
		return IsTieBefore(Left, Right);
	});
}

AUTORTFM_DISABLE void AppendCountLine(FUtf8StringBuilderBase& Builder, const UTF8CHAR* Label, uint64 Count)
{
	Builder.Appendf(UTF8TEXT("%s: %" UINT64_FMT "\n"), Label, Count);
}

enum class ETableAlignment : uint8
{
	Left,
	Right,
};

struct FTableColumn
{
	FUtf8String Header;
	ETableAlignment Alignment;
};

AUTORTFM_DISABLE void AppendTable(
	FUtf8StringBuilderBase& Builder,
	const TArray<FTableColumn>& Columns,
	const TArray<TArray<FUtf8String>>& Rows)
{
	TArray<int32> ColumnWidths;
	ColumnWidths.Reserve(Columns.Num());
	for (const FTableColumn& Column : Columns)
	{
		ColumnWidths.Add(Column.Header.Len());
	}
	for (const TArray<FUtf8String>& Row : Rows)
	{
		checkSlow(Row.Num() == Columns.Num());
		for (int32 ColumnIndex = 0; ColumnIndex < Row.Num(); ++ColumnIndex)
		{
			ColumnWidths[ColumnIndex] = FMath::Max(ColumnWidths[ColumnIndex], Row[ColumnIndex].Len());
		}
	}

	auto&& AppendRow = [&](const TArray<FUtf8String>& Row) {
		for (int32 ColumnIndex = 0; ColumnIndex < Row.Num(); ++ColumnIndex)
		{
			const FUtf8String& Cell = Row[ColumnIndex];
			const int32 Padding = ColumnWidths[ColumnIndex] - Cell.Len();
			Builder.AppendChar(UTF8TEXT(' '));
			if (Columns[ColumnIndex].Alignment == ETableAlignment::Right)
			{
				AppendPadding(Builder, Padding);
				Builder.Append(Cell);
			}
			else
			{
				Builder.Append(Cell);
				AppendPadding(Builder, Padding);
			}
		}
		Builder.AppendChar(UTF8TEXT('\n'));
	};

	TArray<FUtf8String> Headers;
	Headers.Reserve(Columns.Num());
	for (const FTableColumn& Column : Columns)
	{
		Headers.Add(Column.Header);
	}
	AppendRow(Headers);
	for (const TArray<FUtf8String>& Row : Rows)
	{
		AppendRow(Row);
	}
}

AUTORTFM_DISABLE void AppendSection(
	FUtf8StringBuilderBase& Builder,
	const UTF8CHAR* Title,
	const TArray<FTableColumn>& Columns,
	const TArray<TArray<FUtf8String>>& Rows)
{
	Builder.Append(Title);
	Builder.Append(UTF8TEXT(":\n"));
	AppendTable(Builder, Columns, Rows);
	Builder.AppendChar(UTF8TEXT('\n'));
}

struct FOpcodeReportRow
{
	EOpcode Opcode;
	uint64 Dispatches;
	uint64 Samples;
};

template <typename RecordType>
struct TRecordReportRow
{
	RecordType* Record;
	uint64 Samples;
};

using FProcedureReportRow = TRecordReportRow<FProcedureRecord>;
using FNativeReportRow = TRecordReportRow<FNativeRecord>;

struct FSiteReportRow
{
	FProcedureRecord* ProcedureRecord;
	FSiteRecord* SiteRecord;
	uint64 Samples;
};

struct FOpcodeTransitionReportRow
{
	EOpcode PreviousOpcode;
	EOpcode CurrentOpcode;
	uint64 Dispatches;
};

struct FICOpcodeReportRow
{
	EOpcode Opcode;
	uint64 Dispatches;
	uint64 Misses;
};

struct FICSiteReportRow
{
	FProcedureRecord* ProcedureRecord;
	FSiteRecord* SiteRecord;
};

struct FReportRows
{
	TArray<FOpcodeReportRow> Opcodes;
	TArray<FProcedureReportRow> Procedures;
	TArray<FSiteReportRow> Sites;
	TArray<FNativeReportRow> Natives;
	TArray<FOpcodeTransitionReportRow> OpcodeTransitions;
	uint64 NativeSamples{};
	uint64 HostSamples{};
	uint64 VMEntrySamples{};
	uint64 TotalSamples{};
};

template <typename RowType>
AUTORTFM_DISABLE bool IsSiteBefore(const RowType& Left, const RowType& Right)
{
	const int32 FilePathComparison =
		Left.ProcedureRecord->FilePath.Compare(Right.ProcedureRecord->FilePath, ESearchCase::CaseSensitive);
	if (FilePathComparison != 0)
	{
		return FilePathComparison < 0;
	}

	if (Left.SiteRecord->SourceLine != Right.SiteRecord->SourceLine)
	{
		return Left.SiteRecord->SourceLine < Right.SiteRecord->SourceLine;
	}

	const int32 ProcedureNameComparison =
		Left.ProcedureRecord->Name.Compare(Right.ProcedureRecord->Name, ESearchCase::CaseSensitive);
	if (ProcedureNameComparison != 0)
	{
		return ProcedureNameComparison < 0;
	}

	if (Left.SiteRecord->BytecodeOffset != Right.SiteRecord->BytecodeOffset)
	{
		return Left.SiteRecord->BytecodeOffset < Right.SiteRecord->BytecodeOffset;
	}

	return Left.SiteRecord->Opcode < Right.SiteRecord->Opcode;
}

template <typename RecordType>
AUTORTFM_DISABLE void SortBySamples(
	TArray<TRecordReportRow<RecordType>>& Rows, FUtf8String RecordType::*NameMember)
{
	using FRow = TRecordReportRow<RecordType>;
	SortDescending(
		Rows,
		[](const FRow& Row) { return Row.Samples; },
		[NameMember](const FRow& Left, const FRow& Right) {
			return IsStringBefore(Left.Record->*NameMember, Right.Record->*NameMember);
		});
}

} // namespace

FProcedureRecord::FProcedureRecord(VProcedure& Procedure)
	: Name{CopyUniqueString(Procedure.Name.Get(), UTF8TEXT("<anonymous>"))}
	, FilePath{CopyUniqueString(Procedure.FilePath.Get(), UTF8TEXT(""))}
	, RenderedSite{RenderSite(FilePath, GetSourceLine(Procedure, 0), Name, 0)}
{
}

FNativeRecord::FNativeRecord(VNativeProcedure& NativeProcedure)
	: Name{CopyUniqueString(NativeProcedure.Name.Get(), UTF8TEXT("<native>"))}
{
}

struct AUTORTFM_DISABLE FInterpreterProfilerReporter
{
	explicit FInterpreterProfilerReporter(FInterpreterProfiler& InProfiler)
		: Profiler{InProfiler}
	{
	}

	uint64 TotalICMisses() const
	{
		uint64 Total = 0;
		for (uint64 Count : Profiler.OpcodeICMissCounts)
		{
			Total += Count;
		}
		return Total;
	}

	FReportRows BuildReportRows()
	{
		FReportRows Report;
		uint64 OpcodeSampleCounts[OpcodeCount]{};

		uint64 InstructionSamples = 0;
		for (const TPair<const VProcedure*, TUniquePtr<FProcedureRecord>>& ProcedurePair :
			Profiler.ProcedureRecords)
		{
			FProcedureRecord* ProcedureRecord = ProcedurePair.Value.Get();
			uint64 ProcedureSamples = 0;
			for (const TPair<uint64, TUniquePtr<FSiteRecord>>& SitePair : ProcedureRecord->Sites)
			{
				FSiteRecord* SiteRecord = SitePair.Value.Get();
				const uint64 SiteSamples = SiteRecord->SampleCount;
				ProcedureSamples += SiteSamples;
				InstructionSamples += SiteSamples;
				OpcodeSampleCounts[static_cast<uint32>(SiteRecord->Opcode)] += SiteSamples;
				Report.Sites.Add({ProcedureRecord, SiteRecord, SiteSamples});
			}
			Report.Procedures.Add({ProcedureRecord, ProcedureSamples});
		}

		for (const TPair<const VNativeProcedure*, TUniquePtr<FNativeRecord>>& NativePair :
			Profiler.NativeRecords)
		{
			FNativeRecord* NativeRecord = NativePair.Value.Get();
			const uint64 Samples = NativeRecord->SampleCount;
			Report.NativeSamples += Samples;
			Report.Natives.Add({NativeRecord, Samples});
		}

		Report.HostSamples = Profiler.HostSampleCount;
		Report.VMEntrySamples = Profiler.VMEntrySampleCount;
		Report.TotalSamples =
			InstructionSamples + Report.NativeSamples + Report.HostSamples + Report.VMEntrySamples;

		for (uint32 OpcodeIndex = 0; OpcodeIndex < OpcodeCount; ++OpcodeIndex)
		{
			Report.Opcodes.Add({static_cast<EOpcode>(OpcodeIndex),
				Profiler.OpcodeDispatchCounts[OpcodeIndex],
				OpcodeSampleCounts[OpcodeIndex]});
		}

		for (uint32 PreviousIndex = 0; PreviousIndex < OpcodeCount; ++PreviousIndex)
		{
			for (uint32 CurrentIndex = 0; CurrentIndex < OpcodeCount; ++CurrentIndex)
			{
				const uint64 Dispatches =
					Profiler.OpcodeTransitionCounts[PreviousIndex * OpcodeCount + CurrentIndex];
				if (Dispatches == 0)
				{
					continue;
				}

				Report.OpcodeTransitions.Add({static_cast<EOpcode>(PreviousIndex),
					static_cast<EOpcode>(CurrentIndex),
					Dispatches});
			}
		}

		return Report;
	}

	void AppendReport(FUtf8StringBuilderBase& Builder, double WallTimeMilliseconds)
	{
		FReportRows Report = BuildReportRows();

		Builder.Append(UTF8TEXT("--- VERSE VM SELF PROFILER ---\n"));
		AppendCountLine(Builder, UTF8TEXT("opcodes dispatched"), Profiler.TotalDispatches);
		AppendCountLine(Builder, UTF8TEXT("suspension dispatches"), Profiler.SuspensionDispatches);
		AppendCountLine(Builder, UTF8TEXT("verse calls"), Profiler.VerseCalls);
		AppendCountLine(Builder, UTF8TEXT("native calls"), Profiler.NativeCalls);
		Builder.Appendf(UTF8TEXT("wall time: %.3f ms\n"), WallTimeMilliseconds);
		Builder.Appendf(
			UTF8TEXT("wall samples: %" UINT64_FMT " (%.3f ms mean target interval at exit; scheduling can delay samples)\n"),
			Report.TotalSamples,
			double(GetEffectiveSamplingProfilerSettings().IntervalMicroseconds) / 1000.0);
		Builder.Append(UTF8TEXT("counts are exact; sample shares are estimates and include profiler overhead\n"));
		Builder.Append(UTF8TEXT("unsampled work has unknown time; periodic work can bias sampling\n"));
		Builder.Append(UTF8TEXT("sites use FilePath:Line Procedure@BytecodeOffset\n\n"));

		AppendOpcodeHistogram(Builder, Report.Opcodes);
		AppendOpcodeSamples(Builder, Report);
		AppendProcedureSamples(Builder, Report.Procedures, Report.TotalSamples);
		AppendInstructionSamples(Builder, Report.Sites, Report.TotalSamples);
		AppendNativeSamples(Builder, Report.Natives, Report.TotalSamples);
		AppendEagerCallWithSelfPaths(Builder);
		AppendICOpcodeActivity(Builder);
		if (TotalICMisses() != 0)
		{
			AppendICMissesByOpcode(Builder);
			AppendICMissesBySite(Builder);
		}
		AppendOpcodeTransitions(Builder, Report.OpcodeTransitions);
	}

	template <typename MetricGetterType>
	TArray<TArray<FUtf8String>> BuildOpcodeMetricRows(
		TArray<FOpcodeReportRow>& OpcodeRows,
		MetricGetterType GetMetric,
		uint64 Total,
		int32 PercentagePrecision)
	{
		SortDescending(OpcodeRows, GetMetric, &IsOpcodeBefore<FOpcodeReportRow>);

		TArray<TArray<FUtf8String>> Rows;
		for (const FOpcodeReportRow& Row : OpcodeRows)
		{
			const uint64 Metric = GetMetric(Row);
			if (Metric != 0)
			{
				Rows.Add({FormatOpcode(Row.Opcode),
					FormatCount(Metric),
					FormatPercentage(Metric, Total, PercentagePrecision)});
			}
		}
		return Rows;
	}

	void AppendOpcodeHistogram(FUtf8StringBuilderBase& Builder, TArray<FOpcodeReportRow>& OpcodeRows)
	{
		TArray<TArray<FUtf8String>> Rows = BuildOpcodeMetricRows(
			OpcodeRows,
			[](const FOpcodeReportRow& Row) { return Row.Dispatches; },
			Profiler.TotalDispatches,
			1);

		AppendSection(
			Builder,
			UTF8TEXT("opcode histogram (sorted by count)"),
			{
				{    UTF8TEXT("opcode"),  ETableAlignment::Left},
				{UTF8TEXT("dispatches"), ETableAlignment::Right},
				{     UTF8TEXT("share"), ETableAlignment::Right}
        },
			Rows);
	}

	void AppendOpcodeSamples(FUtf8StringBuilderBase& Builder, FReportRows& Report)
	{
		TArray<TArray<FUtf8String>> Rows = BuildOpcodeMetricRows(
			Report.Opcodes,
			[](const FOpcodeReportRow& Row) { return Row.Samples; },
			Report.TotalSamples,
			2);
		Rows.Add({UTF8TEXT("(native)"),
			FormatCount(Report.NativeSamples),
			FormatPercentage(Report.NativeSamples, Report.TotalSamples, 2)});
		Rows.Add({UTF8TEXT("(host)"),
			FormatCount(Report.HostSamples),
			FormatPercentage(Report.HostSamples, Report.TotalSamples, 2)});
		Rows.Add({UTF8TEXT("(VM entry)"),
			FormatCount(Report.VMEntrySamples),
			FormatPercentage(Report.VMEntrySamples, Report.TotalSamples, 2)});

		AppendSection(
			Builder,
			UTF8TEXT("opcode samples"),
			{
				{ UTF8TEXT("opcode"),  ETableAlignment::Left},
				{UTF8TEXT("samples"), ETableAlignment::Right},
				{   UTF8TEXT("wall"), ETableAlignment::Right}
        },
			Rows);
	}

	void AppendProcedureSamples(
		FUtf8StringBuilderBase& Builder, TArray<FProcedureReportRow>& Rows, uint64 TotalSamples)
	{
		SortBySamples(Rows, &FProcedureRecord::RenderedSite);

		TArray<TArray<FUtf8String>> TableRows;
		for (const FProcedureReportRow& Row : TopRows(Rows, TopSiteRowCount))
		{
			TableRows.Add({FormatCount(Row.Record->DispatchCount),
				FormatCount(Row.Samples),
				FormatPercentage(Row.Samples, TotalSamples, 2),
				Row.Record->RenderedSite});
		}

		AppendSection(
			Builder,
			UTF8TEXT("function samples (top 25; native and host work excluded)"),
			{
				{UTF8TEXT("dispatches"), ETableAlignment::Right},
				{   UTF8TEXT("samples"), ETableAlignment::Right},
				{      UTF8TEXT("wall"), ETableAlignment::Right},
				{      UTF8TEXT("site"),  ETableAlignment::Left}
        },
			TableRows);
	}

	void AppendInstructionSamples(
		FUtf8StringBuilderBase& Builder, TArray<FSiteReportRow>& Rows, uint64 TotalSamples)
	{
		SortDescending(
			Rows,
			[](const FSiteReportRow& Row) { return Row.Samples; },
			&IsSiteBefore<FSiteReportRow>);

		TArray<TArray<FUtf8String>> TableRows;
		for (const FSiteReportRow& Row : TopRows(Rows, TopSiteRowCount))
		{
			TableRows.Add({FormatOpcode(Row.SiteRecord->Opcode),
				FormatCount(Row.SiteRecord->DispatchCount),
				FormatCount(Row.Samples),
				FormatPercentage(Row.Samples, TotalSamples, 2),
				RenderSite(*Row.ProcedureRecord, *Row.SiteRecord)});
		}

		AppendSection(
			Builder,
			UTF8TEXT("instruction samples (top 25; native and host work excluded)"),
			{
				{    UTF8TEXT("opcode"),  ETableAlignment::Left},
				{UTF8TEXT("dispatches"), ETableAlignment::Right},
				{   UTF8TEXT("samples"), ETableAlignment::Right},
				{      UTF8TEXT("wall"), ETableAlignment::Right},
				{      UTF8TEXT("site"),  ETableAlignment::Left}
        },
			TableRows);
	}

	void AppendNativeSamples(
		FUtf8StringBuilderBase& Builder, TArray<FNativeReportRow>& Rows, uint64 TotalSamples)
	{
		SortBySamples(Rows, &FNativeRecord::Name);

		TArray<TArray<FUtf8String>> TableRows;
		for (const FNativeReportRow& Row : Rows)
		{
			if (Row.Record->CallCount != 0 || Row.Samples != 0)
			{
				TableRows.Add({FormatCount(Row.Record->CallCount),
					FormatCount(Row.Samples),
					FormatPercentage(Row.Samples, TotalSamples, 2),
					Row.Record->Name});
			}
		}

		AppendSection(
			Builder,
			UTF8TEXT("native procedure samples"),
			{
				{           UTF8TEXT("calls"), ETableAlignment::Right},
				{         UTF8TEXT("samples"), ETableAlignment::Right},
				{            UTF8TEXT("wall"), ETableAlignment::Right},
				{UTF8TEXT("native procedure"),  ETableAlignment::Left}
        },
			TableRows);
	}

	void AppendEagerCallWithSelfPaths(FUtf8StringBuilderBase& Builder)
	{
		const uint64 TotalCount{Profiler.EagerCallWithSelfFastCount + Profiler.EagerCallWithSelfSlowCount};
		TArray<TArray<FUtf8String>> Rows;
		Rows.Add({UTF8TEXT("fast"),
			FormatCount(Profiler.EagerCallWithSelfFastCount),
			FormatPercentage(Profiler.EagerCallWithSelfFastCount, TotalCount, 2)});
		Rows.Add({UTF8TEXT("slow"),
			FormatCount(Profiler.EagerCallWithSelfSlowCount),
			FormatPercentage(Profiler.EagerCallWithSelfSlowCount, TotalCount, 2)});

		AppendSection(
			Builder,
			UTF8TEXT("Eager CallWithSelf paths"),
			{
				{      UTF8TEXT("path"),  ETableAlignment::Left},
				{UTF8TEXT("dispatches"), ETableAlignment::Right},
				{     UTF8TEXT("share"), ETableAlignment::Right}
        },
			Rows);
	}

	void AppendICOpcodeActivity(FUtf8StringBuilderBase& Builder)
	{
		TArray<TArray<FUtf8String>> Rows;
		for (EOpcode Opcode : ICOpcodes)
		{
			const uint32 OpcodeIndex = static_cast<uint32>(Opcode);
			const uint64 Dispatches = Profiler.OpcodeDispatchCounts[OpcodeIndex];
			const uint64 Misses = Profiler.OpcodeICMissCounts[OpcodeIndex];
			const uint64 Hits = Dispatches >= Misses ? Dispatches - Misses : 0;
			Rows.Add({FormatOpcode(Opcode),
				FormatCount(Dispatches),
				FormatCount(Misses),
				FormatCount(Hits)});
		}

		AppendSection(
			Builder,
			UTF8TEXT("IC opcode activity"),
			{
				{    UTF8TEXT("opcode"),  ETableAlignment::Left},
				{UTF8TEXT("dispatches"), ETableAlignment::Right},
				{    UTF8TEXT("misses"), ETableAlignment::Right},
				{      UTF8TEXT("hits"), ETableAlignment::Right}
        },
			Rows);
	}

	void AppendICMissesByOpcode(FUtf8StringBuilderBase& Builder)
	{
		TArray<FICOpcodeReportRow> OpcodeRows;
		for (uint32 OpcodeIndex = 0; OpcodeIndex < OpcodeCount; ++OpcodeIndex)
		{
			if (Profiler.OpcodeICMissCounts[OpcodeIndex] != 0)
			{
				OpcodeRows.Add({static_cast<EOpcode>(OpcodeIndex),
					Profiler.OpcodeDispatchCounts[OpcodeIndex],
					Profiler.OpcodeICMissCounts[OpcodeIndex]});
			}
		}
		SortDescending(
			OpcodeRows,
			[](const FICOpcodeReportRow& Row) { return Row.Misses; },
			&IsOpcodeBefore<FICOpcodeReportRow>);

		TArray<TArray<FUtf8String>> TableRows;
		for (const FICOpcodeReportRow& Row : OpcodeRows)
		{
			TableRows.Add({FormatOpcode(Row.Opcode),
				FormatCount(Row.Dispatches),
				FormatCount(Row.Misses),
				FormatPercentage(Row.Misses, Row.Dispatches, 2)});
		}

		AppendSection(
			Builder,
			UTF8TEXT("IC misses (sorted by miss count)"),
			{
				{    UTF8TEXT("opcode"),  ETableAlignment::Left},
				{UTF8TEXT("dispatches"), ETableAlignment::Right},
				{    UTF8TEXT("misses"), ETableAlignment::Right},
				{      UTF8TEXT("miss"), ETableAlignment::Right}
        },
			TableRows);
	}

	void AppendICMissesBySite(FUtf8StringBuilderBase& Builder)
	{
		TArray<FICSiteReportRow> MissSites;
		for (const TPair<const VProcedure*, TUniquePtr<FProcedureRecord>>& ProcedurePair :
			Profiler.ProcedureRecords)
		{
			for (const TPair<uint64, TUniquePtr<FSiteRecord>>& SitePair : ProcedurePair.Value->Sites)
			{
				if (SitePair.Value->ICMissTotal() != 0)
				{
					MissSites.Add({ProcedurePair.Value.Get(), SitePair.Value.Get()});
				}
			}
		}
		SortDescending(
			MissSites,
			[](const FICSiteReportRow& Row) { return Row.SiteRecord->ICMissTotal(); },
			&IsSiteBefore<FICSiteReportRow>);

		TArray<TArray<FUtf8String>> TableRows;
		for (const FICSiteReportRow& Row : TopRows(MissSites, TopSiteRowCount))
		{
			FSiteRecord* SiteRecord = Row.SiteRecord;
			TableRows.Add({FormatOpcode(SiteRecord->Opcode),
				FormatCount(SiteRecord->DispatchCount),
				FormatCount(SiteRecord->ICMissTotal()),
				FormatPercentage(SiteRecord->ICMissTotal(), SiteRecord->DispatchCount, 2),
				FormatCount(SiteRecord->ICMissCount(EInterpreterICMiss::FirstFill)),
				FormatCount(SiteRecord->ICMissCount(EInterpreterICMiss::Changed)),
				RenderSite(*Row.ProcedureRecord, *SiteRecord)});
		}

		AppendSection(
			Builder,
			UTF8TEXT("IC misses by instruction (top 25 by misses)"),
			{
				{    UTF8TEXT("opcode"),  ETableAlignment::Left},
				{UTF8TEXT("dispatches"), ETableAlignment::Right},
				{    UTF8TEXT("misses"), ETableAlignment::Right},
				{      UTF8TEXT("miss"), ETableAlignment::Right},
				{UTF8TEXT("first fill"), ETableAlignment::Right},
				{   UTF8TEXT("changed"), ETableAlignment::Right},
				{      UTF8TEXT("site"),  ETableAlignment::Left}
        },
			TableRows);
	}

	void AppendOpcodeTransitions(FUtf8StringBuilderBase& Builder, TArray<FOpcodeTransitionReportRow>& Rows)
	{
		SortDescending(
			Rows,
			[](const FOpcodeTransitionReportRow& Row) { return Row.Dispatches; },
			[](const FOpcodeTransitionReportRow& Left, const FOpcodeTransitionReportRow& Right) {
				if (Left.PreviousOpcode != Right.PreviousOpcode)
				{
					return Left.PreviousOpcode < Right.PreviousOpcode;
				}
				return Left.CurrentOpcode < Right.CurrentOpcode;
			});

		TArray<TArray<FUtf8String>> TableRows;
		for (const FOpcodeTransitionReportRow& Row : TopRows(Rows, TopOpcodeTransitionRowCount))
		{
			TableRows.Add({FormatOpcode(Row.PreviousOpcode),
				FormatOpcode(Row.CurrentOpcode),
				FormatCount(Row.Dispatches),
				FormatPercentage(Row.Dispatches, Profiler.TotalDispatches, 1)});
		}

		AppendSection(
			Builder,
			UTF8TEXT("top opcode transitions by count (prev -> curr)"),
			{
				{UTF8TEXT("previous opcode"),  ETableAlignment::Left},
				{ UTF8TEXT("current opcode"),  ETableAlignment::Left},
				{     UTF8TEXT("dispatches"), ETableAlignment::Right},
				{          UTF8TEXT("share"), ETableAlignment::Right}
        },
			TableRows);
	}

	FInterpreterProfiler& Profiler;
};

bool FInterpreterProfiler::Start()
{
	if (bStarted)
	{
		return false;
	}

	bStarted = true;
	StartTimeSeconds = FPlatformTime::Seconds();
	FCoreDelegates::OnExit.AddRaw(this, &FInterpreterProfiler::StopAndReport);
	return true;
}

void FInterpreterProfiler::StartSampling()
{
	FSamplingProfiler* SamplingProfiler = GetSamplingProfiler();
	if (!SamplingProfiler)
	{
		SamplingProfiler = new FSamplingProfiler();
		SetSamplingProfiler(SamplingProfiler);
	}
	SamplingProfiler->Start();
}

void FInterpreterProfiler::StopAndReport()
{
	if (!bStarted || bReportWritten)
	{
		return;
	}

	bReportWritten = true;
	ActiveSampleCounter.store(nullptr, std::memory_order_release);
	const double StopTimeSeconds = FPlatformTime::Seconds();

	if (FSamplingProfiler* SamplingProfiler = GetSamplingProfiler())
	{
		SamplingProfiler->StopAndWaitForExit();
	}

	const double WallTimeMilliseconds = (StopTimeSeconds - StartTimeSeconds) * 1000.0;

	TUtf8StringBuilder<16384> Builder;
	FInterpreterProfilerReporter Reporter{*this};
	Reporter.AppendReport(Builder, WallTimeMilliseconds);
	UE_LOGF(LogVerseVM, Display, "%s", *Builder);
}

FProcedureRecord* FInterpreterProfiler::GetProcedureRecord(VProcedure& Procedure)
{
	if (TUniquePtr<FProcedureRecord>* ExistingRecord = ProcedureRecords.Find(&Procedure))
	{
		return ExistingRecord->Get();
	}

	TUniquePtr<FProcedureRecord> NewRecord = MakeUnique<FProcedureRecord>(Procedure);
	FProcedureRecord* ProcedureRecord = NewRecord.Get();
	ProcedureRecords.Add(&Procedure, MoveTemp(NewRecord));
	return ProcedureRecord;
}

FSiteRecord* FInterpreterProfiler::GetSiteRecord(
	FProcedureRecord& ProcedureRecord, VProcedure& Procedure, EOpcode Opcode, uint32 BytecodeOffset)
{
	const uint64 SiteKey =
		(static_cast<uint64>(BytecodeOffset) << 32) | static_cast<uint32>(Opcode);
	if (CachedProcedureRecord == &ProcedureRecord && CachedSiteKey == SiteKey)
	{
		return CachedSiteRecord;
	}

	FSiteRecord* SiteRecord = nullptr;
	if (TUniquePtr<FSiteRecord>* ExistingRecord = ProcedureRecord.Sites.Find(SiteKey))
	{
		SiteRecord = ExistingRecord->Get();
	}
	else
	{
		const uint32 SourceLine = GetSourceLine(Procedure, BytecodeOffset);
		TUniquePtr<FSiteRecord> NewRecord = MakeUnique<FSiteRecord>(Opcode, BytecodeOffset, SourceLine);
		SiteRecord = NewRecord.Get();
		ProcedureRecord.Sites.Add(SiteKey, MoveTemp(NewRecord));
	}

	CachedProcedureRecord = &ProcedureRecord;
	CachedSiteKey = SiteKey;
	CachedSiteRecord = SiteRecord;
	return SiteRecord;
}

FNativeRecord* FInterpreterProfiler::GetNativeRecord(VNativeProcedure& NativeProcedure)
{
	if (TUniquePtr<FNativeRecord>* ExistingRecord = NativeRecords.Find(&NativeProcedure))
	{
		return ExistingRecord->Get();
	}

	TUniquePtr<FNativeRecord> NewRecord = MakeUnique<FNativeRecord>(NativeProcedure);
	FNativeRecord* NativeRecord = NewRecord.Get();
	NativeRecords.Add(&NativeProcedure, MoveTemp(NewRecord));
	return NativeRecord;
}

FInterpreterProfiler GInterpreterProfiler;
} // namespace Verse

#endif
