// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Model/FileActivity.h"
#include "Model/IntervalTimeline.h"
#include "AnalysisServicePrivate.h"
#include "Containers/Set.h"
#include "Containers/StringView.h"
#include "Templates/Tuple.h"
#include <limits>

namespace TraceServices
{

FFileActivityProvider::FFileActivityProvider(IAnalysisSession& InSession)
	: Session(InSession)
	, Files(InSession.GetLinearAllocator(), 1024)
	, FileActivities(InSession.GetLinearAllocator(), 1024)
	, FileActivityTable(FileActivities)
{
	FileActivityTable.EditLayout().
		AddColumn<const TCHAR*>([](const FFileActivity& Row)
			{
				return Row.File ? Row.File->Path : TEXT("N/A");
			},
			TEXT("File")).
		AddColumn(&FFileActivity::StartTime, TEXT("StartTime")).
		AddColumn(&FFileActivity::EndTime, TEXT("EndTime")).
		AddColumn(&FFileActivity::ThreadId, TEXT("ThreadId")).
		AddColumn<const TCHAR*>([](const FFileActivity& Row)
			{
				return GetFileActivityTypeString(Row.ActivityType);
			},
			TEXT("Type")).
		AddColumn(&FFileActivity::Offset, TEXT("Offset")).
		AddColumn(&FFileActivity::Size, TEXT("Size")).
		AddColumn(&FFileActivity::ActualSize, TEXT("ActualSize")).
		AddColumn(&FFileActivity::Failed, TEXT("Failed")).
		AddColumn<const TCHAR*>([](const FFileActivity& Row) -> const TCHAR*
			{
				if (Row.ActivityType != FileActivityType_Read && Row.ActivityType != FileActivityType_Write)
				{
					return TEXT("");
				}
				return Row.bIsContiguous ? TEXT("Contiguous") : TEXT("Noncontiguous");
			},
			TEXT("Contiguity"));

	FileActivityTableRowLayout.
		AddColumn(&FFileActivityTableRow::Path, TEXT("File")).
		AddColumn(&FFileActivityTableRow::Type, TEXT("Type")).
		// Constant 1 per row, summed on group rows to give the operation count per group.
		AddColumn<int32>([](const FFileActivityTableRow& Row) { return 1; }, TEXT("Count"), TableColumnDisplayHint_Summable).
		AddColumn(&FFileActivityTableRow::StartTime, TEXT("StartTime"), TableColumnDisplayHint_Time).
		AddColumn(&FFileActivityTableRow::Duration, TEXT("Duration"), TableColumnDisplayHint_Time | TableColumnDisplayHint_Summable).
		AddColumn(&FFileActivityTableRow::Offset, TEXT("Offset"), TableColumnDisplayHint_Memory).
		AddColumn(&FFileActivityTableRow::Size, TEXT("Size"), TableColumnDisplayHint_Memory | TableColumnDisplayHint_Summable).
		AddColumn(&FFileActivityTableRow::ActualSize, TEXT("ActualSize"), TableColumnDisplayHint_Memory | TableColumnDisplayHint_Summable | TableColumnDisplayHint_HiddenByDefault).
		// A rate must not carry the Memory hint (it is not a byte count) nor Summable (summing rates is meaningless).
		AddColumn(&FFileActivityTableRow::BandwidthMiBPerSecond, TEXT("Bandwidth"), TableColumnDisplayHint_MiBPerSecond).
		AddColumn(&FFileActivityTableRow::Contiguity, TEXT("Contiguity")).
		AddColumn(&FFileActivityTableRow::Repetition, TEXT("Repetition")).
		AddColumn(&FFileActivityTableRow::RangeRepetition, TEXT("RangeRepetition")).
		AddColumn(&FFileActivityTableRow::ThreadId, TEXT("ThreadId"), TableColumnDisplayHint_HiddenByDefault).
		AddColumn(&FFileActivityTableRow::bFailed, TEXT("Failed"), TableColumnDisplayHint_HiddenByDefault);
}

ITable<FFileActivityTableRow>* FFileActivityProvider::CreateFileActivityTable(double IntervalStart, double IntervalEnd) const
{
	TTable<FFileActivityTableRow>* Table = new TTable<FFileActivityTableRow>(FileActivityTableRowLayout);

	// File, offset and size of the reads in this interval, so a read can be reported as repeated within the
	// interval separately from repeating one that fell outside it.
	TSet<TTuple<uint32, uint64, uint64>> RangeReadExtents;

	for (const FFileActivity& FileActivity : FileActivities)
	{
		if (FileActivity.ActivityType != FileActivityType_Read && FileActivity.ActivityType != FileActivityType_Write)
		{
			continue;
		}
		if (FileActivity.EndTime < IntervalStart || FileActivity.StartTime > IntervalEnd)
		{
			continue;
		}

		FFileActivityTableRow& Row = Table->AddRow();
		Row.Path = FileActivity.File ? FileActivity.File->Path : TEXT("N/A");
		Row.Type = GetFileActivityTypeString(FileActivity.ActivityType);
		Row.StartTime = FileActivity.StartTime;
		Row.Offset = FileActivity.Offset;
		Row.Size = FileActivity.Size;
		Row.ActualSize = FileActivity.ActualSize;
		Row.ThreadId = FileActivity.ThreadId;
		Row.Contiguity = FileActivity.bIsContiguous ? TEXT("Contiguous") : TEXT("Noncontiguous");
		Row.Repetition = (FileActivity.ActivityType != FileActivityType_Read) ? TEXT("")
			: (FileActivity.bIsRepeatRead ? TEXT("Repeat") : TEXT("First"));
		Row.bFailed = FileActivity.Failed;

		if (FileActivity.ActivityType == FileActivityType_Read)
		{
			bool bAlreadyReadInRange = false;
			const uint32 FileId = FileActivity.File ? FileActivity.File->Id : uint32(-1);
			RangeReadExtents.Add(MakeTuple(FileId, FileActivity.Offset, FileActivity.Size), &bAlreadyReadInRange);
			Row.RangeRepetition = bAlreadyReadInRange ? TEXT("Repeat") : TEXT("First");
		}
		else
		{
			Row.RangeRepetition = TEXT("");
		}

		// EndTime stays infinite for an activity whose End event never arrived (truncated trace, killed
		// process, dropped completion), so neither duration nor bandwidth is knowable for those.
		const double Duration = FileActivity.EndTime - FileActivity.StartTime;
		if (Duration > 0.0 && Duration != std::numeric_limits<double>::infinity())
		{
			Row.Duration = Duration;
			Row.BandwidthMiBPerSecond = static_cast<double>(FileActivity.ActualSize) / Duration / (1024.0 * 1024.0);
		}
	}

	return Table;
}

void FFileActivityProvider::EnumerateFileActivity(TFunctionRef<bool(const FFileInfo&, const Timeline&)> Callback) const
{
	for (uint64 FileIndex = 0, FileCount = Files.Num(); FileIndex < FileCount; ++FileIndex)
	{
		const FFileInfoInternal& FileInfoInternal = Files[FileIndex];
		if (!Callback(FileInfoInternal.FileInfo, *FileInfoInternal.ActivityTimeline))
		{
			return;
		}
	}
}

const ITable<FFileActivity>& FFileActivityProvider::GetFileActivityTable() const
{
	return FileActivityTable;
}

uint32 FFileActivityProvider::GetFileIndex(const TCHAR* Path)
{
	uint32 FileIndex = static_cast<uint32>(Files.Num());
	FFileInfoInternal& FileInfo = Files.PushBack();
	FileInfo.FileInfo.Id = FileIndex;
	FileInfo.FileInfo.Path = Session.StoreString(Path);

	// Classified once per file, so contiguity does not pay for a string compare per operation.
	const FStringView PathView(FileInfo.FileInfo.Path);
	FileInfo.bIsHostStorage = PathView.StartsWith(TEXT("host:")) || PathView.StartsWith(TEXT("hostwrite:"));

	FileInfo.ActivityTimeline = MakeShared<TimelineInternal>(Session.GetLinearAllocator());
	return FileIndex;
}

uint32 FFileActivityProvider::GetUnknownFileIndex()
{
	return GetFileIndex(TEXT("Unknown"));
}

uint64 FFileActivityProvider::BeginActivity(uint32 FileIndex, EFileActivityType Type, uint32 ThreadId, uint64 Offset, uint64 Size, double Time)
{
	FFileInfoInternal& FileInfo = Files[FileIndex];
	FFileActivity& FileActivity = FileActivities.PushBack();
	FileActivity.File = &FileInfo.FileInfo;
	FileActivity.Offset = Offset;
	FileActivity.Size = Size;
	FileActivity.ActualSize = 0;
	FileActivity.StartTime = Time;
	FileActivity.EndTime = std::numeric_limits<double>::infinity();
	FileActivity.ThreadId = ThreadId;
	FileActivity.Failed = false;
	FileActivity.ActivityType = Type;
	FileActivity.FileHandle = uint64(-1);
	FileActivity.ReadWriteHandle = uint64(-1);

	if (Type == FileActivityType_Open || Type == FileActivityType_ReOpen)
	{
		// A new open session cannot continue from the previous one, so its first access is not contiguous.
		FileInfo.ContiguousReadOffset.Reset();
		FileInfo.ContiguousWriteOffset.Reset();
	}
	else if (Type == FileActivityType_Read || Type == FileActivityType_Write)
	{
		TOptional<uint64>& ContiguousOffset = (Type == FileActivityType_Read) ? FileInfo.ContiguousReadOffset : FileInfo.ContiguousWriteOffset;

		FileActivity.bIsContiguous = ContiguousOffset.IsSet() && ContiguousOffset.GetValue() == Offset;

		if (Type == FileActivityType_Read)
		{
			bool bAlreadyRead = false;
			FileInfo.ReadExtents.Add(TPair<uint64, uint64>(Offset, Size), &bAlreadyRead);
			FileActivity.bIsRepeatRead = bAlreadyRead;
		}

#if INSIGHTS_GLOBAL_FILE_CONTIGUITY
		// Host traffic goes over the network, so it neither consumes nor advances the local cursor: writing
		// the log must not break the contiguity of a pak read stream.
		if (!FileInfo.bIsHostStorage)
		{
			FileActivity.bIsContiguous &= LastAccessFileIndex.IsSet() && LastAccessFileIndex.GetValue() == FileIndex;
			LastAccessFileIndex = FileIndex;
		}
#endif

		// Size, not ActualSize: a short read is a separate anomaly, and ActualSize is not known until EndActivity.
		ContiguousOffset = Offset + Size;
	}

	return FileInfo.ActivityTimeline->AppendBeginEvent(Time, &FileActivity);
}

void FFileActivityProvider::EndActivity(uint32 FileIndex, uint64 ActivityIndex, uint64 ActualSize, double Time, bool Failed)
{
	FFileInfoInternal& FileInfo = Files[FileIndex];
	FFileActivity* Activity = FileInfo.ActivityTimeline->EndEvent(ActivityIndex, Time);
	Activity->ActualSize = ActualSize;
	Activity->EndTime = Time;
	Activity->Failed = Failed;
}

void FFileActivityProvider::SetActivityFileHandle(uint32 FileIndex, uint64 ActivityIndex, uint64 FileHandle)
{
	FFileInfoInternal& FileInfo = Files[FileIndex];
	FFileActivity* Activity = FileInfo.ActivityTimeline->GetEvent(ActivityIndex);
	Activity->FileHandle = FileHandle;
}

void FFileActivityProvider::SetActivityReadWriteHandle(uint32 FileIndex, uint64 ActivityIndex, uint64 ReadWriteHandle)
{
	FFileInfoInternal& FileInfo = Files[FileIndex];
	FFileActivity* Activity = FileInfo.ActivityTimeline->GetEvent(ActivityIndex);
	Activity->ReadWriteHandle = ReadWriteHandle;
}

void FFileActivityProvider::CheckActivityReadWriteHandle(uint32 FileIndex, uint64 ActivityIndex, uint64 ReadWriteHandle)
{
	FFileInfoInternal& FileInfo = Files[FileIndex];
	FFileActivity* Activity = FileInfo.ActivityTimeline->GetEvent(ActivityIndex);
	check(Activity->ReadWriteHandle == ReadWriteHandle);
}

const TCHAR* FFileActivityProvider::GetFilePath(uint32 FileIndex) const
{
	return Files[FileIndex].FileInfo.Path;
}

const TCHAR* GetFileActivityTypeString(EFileActivityType ActivityType)
{
	switch (ActivityType)
	{
	case FileActivityType_Open:
		return TEXT("Open");
	case FileActivityType_Close:
		return TEXT("Close");
	case FileActivityType_Read:
		return TEXT("Read");
	case FileActivityType_Write:
		return TEXT("Write");
	}
	return TEXT("Invalid");
}

} // namespace TraceServices
