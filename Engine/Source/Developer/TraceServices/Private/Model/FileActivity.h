// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "TraceServices/Model/AnalysisSession.h"
#include "Common/PagedArray.h"
#include "Model/IntervalTimeline.h"
#include "TraceServices/Model/LoadTimeProfiler.h"
#include "Containers/Set.h"
#include "Containers/UnrealString.h"
#include "Misc/Optional.h"
#include "Templates/SharedPointer.h"
#include "Model/Tables.h"

// Approximates device-level locality, so thrashing between two files reads as noncontiguous rather than being hidden by
// per-file assessment. Host files are excluded, being network backed. An approximation either way: trace order is submission 
// order, not the order the medium serviced requests.
// Set to 0 to assess each file's read/write stream independently.
#define INSIGHTS_GLOBAL_FILE_CONTIGUITY 1

namespace TraceServices
{

class FAnalysisSessionLock;

class FFileActivityProvider
	: public IFileActivityProvider
{
public:
	struct FTimelineSettings
	{
		enum
		{
			EventsPerPage = 128
		};
	};
	typedef TIntervalTimeline<FFileActivity*, FTimelineSettings> TimelineInternal;

	explicit FFileActivityProvider(IAnalysisSession& Session);
	virtual ~FFileActivityProvider() = default;

	virtual void EnumerateFileActivity(TFunctionRef<bool(const FFileInfo&, const Timeline&)> Callback) const override;
	virtual const ITable<FFileActivity>& GetFileActivityTable() const override;
	virtual ITable<FFileActivityTableRow>* CreateFileActivityTable(double IntervalStart, double IntervalEnd) const override;
	uint32 GetFileIndex(const TCHAR* Path);
	uint32 GetUnknownFileIndex();
	uint64 BeginActivity(uint32 FileIndex, EFileActivityType Type, uint32 ThreadId, uint64 Offset, uint64 Size, double Time);
	void EndActivity(uint32 FileIndex, uint64 ActivityIndex, uint64 ActualSize, double Time, bool Failed);
	void SetActivityFileHandle(uint32 FileIndex, uint64 ActivityIndex, uint64 FileHandle);
	void SetActivityReadWriteHandle(uint32 FileIndex, uint64 ActivityIndex, uint64 ReadWriteHandle);
	void CheckActivityReadWriteHandle(uint32 FileIndex, uint64 ActivityIndex, uint64 ReadWriteHandle);
	const TCHAR* GetFilePath(uint32 FileIndex) const;

private:
	struct FFileInfoInternal
	{
		FFileInfo FileInfo;
		TSharedPtr<TimelineInternal> ActivityTimeline;

		// Offset at which a contiguous follow-up to this file's last Read (or Write) would start. Tracked
		// separately so an interleaved write does not appear to break a sequential read stream.
		TOptional<uint64> ContiguousReadOffset;
		TOptional<uint64> ContiguousWriteOffset;

		// Reached over the dev connection rather than local storage. Best effort: the scheme list is not
		// exhaustive across platforms.
		bool bIsHostStorage = false;

		// Offset and size of every read issued against this file, to detect reads of bytes already read.
		TSet<TPair<uint64, uint64>> ReadExtents;
	};

#if INSIGHTS_GLOBAL_FILE_CONTIGUITY
	TOptional<uint32> LastAccessFileIndex; // file of the most recent Read/Write, across all files
#endif

	IAnalysisSession& Session;
	TPagedArray<FFileInfoInternal> Files;
	TPagedArray<FFileActivity> FileActivities;
	TTableView<FFileActivity> FileActivityTable;
	TTableLayout<FFileActivityTableRow> FileActivityTableRowLayout;
};

} // namespace TraceServices
