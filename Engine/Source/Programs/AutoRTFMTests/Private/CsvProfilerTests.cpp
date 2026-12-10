// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Async/TaskGraphInterfaces.h"
#include "AutoRTFM/Testing.h"
#include "Catch2Includes.h"
#include "CoreTypes.h"
#include "HAL/FileManager.h"
#include "Misc/Guid.h"
#include "ProfilingDebugging/CsvProfiler.h"
#include "Trace/Trace.h"
#include "Trace/Trace.inl"

#if !CSV_PROFILER
#error Test relies on CsvProfiler!
#endif

CSV_DEFINE_CATEGORY(MyFalseCategory, false);
CSV_DEFINE_CATEGORY(MyTrueCategory, true);

CSV_DEFINE_CATEGORY(MyIntCategory, true);
CSV_DEFINE_CATEGORY(MyFloatCategory, true);
CSV_DEFINE_CATEGORY(MyDoubleCategory, true);

namespace
{

// Starts a CSV capture that writes to a file of its own, and deletes that file
// when destroyed. The default capture filename has a resolution of one second,
// so two captures in quick succession would share a file. If anything still
// holds the first file open, such as a virus scanner or another test process,
// the second capture fails to create it and silently never starts.
class FScopedCsvCapture final
{
public:
	FScopedCsvCapture()
		: Filename(FString::Printf(TEXT("AutoRTFMTests-%s"), *FGuid::NewGuid().ToString()))
	{
		FCsvProfiler::Get()->BeginCapture(-1, FString(), Filename);
		FCsvProfiler::Get()->BeginFrame();
		REQUIRE(FCsvProfiler::IsCapturing());
	}

	~FScopedCsvCapture()
	{
		IFileManager::Get().Delete(*(FCsvProfiler::GetDefaultDirectory() + Filename + TEXT(".csv")));
	}

	// Pumps the frames that a requested end of capture takes to complete. The
	// test binary has no CSV processing thread, so the file is written by the
	// time this returns.
	static void FinishEndCapture()
	{
		FCsvProfiler::Get()->EndFrame();
		FCsvProfiler::Get()->EndFrame();
		CATCH_CHECK(!FCsvProfiler::IsCapturing());
		CATCH_CHECK(!FCsvProfiler::Get()->IsWritingFile());
	}

private:
	FString Filename;
};

}

TEST_CASE("CsvProfiler")
{
	struct RAII final
	{
		FScopedCsvCapture Capture;

		~RAII()
		{
			FCsvProfiler::Get()->EndCapture();
			FScopedCsvCapture::FinishEndCapture();
		}
	} _;

	AutoRTFM::Testing::Abort([&]
	{
		CSV_EVENT(MyFalseCategory, TEXT("HEREWEGO"));
		AutoRTFM::AbortTransaction();
	});

	AutoRTFM::Testing::Commit([&]
	{
		CSV_EVENT(MyFalseCategory, TEXT("HEREWEGO"));
	});

	AutoRTFM::Testing::Abort([&]
	{
		CSV_EVENT(MyTrueCategory, TEXT("HEREWEGO"));
		AutoRTFM::AbortTransaction();
	});

	AutoRTFM::Testing::Commit([&]
	{
		CSV_EVENT(MyTrueCategory, TEXT("HEREWEGO"));
	});

	AutoRTFM::Testing::Abort([&]
	{
		CSV_EVENT(MyFalseCategory, TEXT("HEREWEGO"));
		CSV_SCOPED_TIMING_STAT(MyFalseCategory, Event);
		AutoRTFM::AbortTransaction();
	});

	AutoRTFM::Testing::Commit([&]
	{
		CSV_EVENT(MyFalseCategory, TEXT("HEREWEGO"));
		CSV_SCOPED_TIMING_STAT(MyFalseCategory, Event);
	});

	AutoRTFM::Testing::Abort([&]
	{
		CSV_EVENT(MyTrueCategory, TEXT("HEREWEGO"));
		CSV_SCOPED_TIMING_STAT(MyTrueCategory, Event);
		AutoRTFM::AbortTransaction();
	});

	AutoRTFM::Testing::Commit([&]
	{
		CSV_EVENT(MyTrueCategory, TEXT("HEREWEGO"));
		CSV_SCOPED_TIMING_STAT(MyTrueCategory, Event);
	});

	AutoRTFM::Testing::Commit([&]
	{
		CSV_CUSTOM_STAT(MyFalseCategory, SomeStat, 42, ECsvCustomStatOp::Max);
	});

	AutoRTFM::Testing::Commit([&]
	{
		CSV_CUSTOM_STAT(MyTrueCategory, SomeStat, 42, ECsvCustomStatOp::Max);
	});

	AutoRTFM::Testing::Commit([&]
	{
		CSV_CUSTOM_STAT_GLOBAL(SomeStat, 42, ECsvCustomStatOp::Max);
	});

	AutoRTFM::Testing::Commit([&]
	{
		CSV_CUSTOM_STAT_GLOBAL(SomeStat, 42, ECsvCustomStatOp::Max);
	});

	AutoRTFM::Testing::Commit([&]
	{
		FName Name(TEXT("Wowwee"));
		FCsvProfiler::RecordCustomStat(Name, CSV_CATEGORY_INDEX(MyIntCategory), 42, ECsvCustomStatOp::Accumulate);
	});

	AutoRTFM::Testing::Commit([&]
	{
		FCsvProfiler::RecordCustomStat("Wowwee", CSV_CATEGORY_INDEX(MyIntCategory), 42, ECsvCustomStatOp::Accumulate);
	});

	AutoRTFM::Testing::Commit([&]
	{
		FName Name(TEXT("Wowwee"));
		FCsvProfiler::RecordCustomStat(Name, CSV_CATEGORY_INDEX(MyFloatCategory), static_cast<float>(42), ECsvCustomStatOp::Accumulate);
	});

	AutoRTFM::Testing::Commit([&]
	{
		FCsvProfiler::RecordCustomStat("Wowwee", CSV_CATEGORY_INDEX(MyFloatCategory), static_cast<float>(42), ECsvCustomStatOp::Accumulate);
	});

	AutoRTFM::Testing::Commit([&]
	{
		FName Name(TEXT("Wowwee"));
		FCsvProfiler::RecordCustomStat(Name, CSV_CATEGORY_INDEX(MyDoubleCategory), static_cast<double>(42), ECsvCustomStatOp::Accumulate);
	});

	AutoRTFM::Testing::Commit([&]
	{
		FCsvProfiler::RecordCustomStat("Wowwee", CSV_CATEGORY_INDEX(MyDoubleCategory), static_cast<double>(42), ECsvCustomStatOp::Accumulate);
	});

	AutoRTFM::Testing::Commit([&]
	{
		FCsvProfiler::SetMetadata(TEXT("SomeKey"), TEXT("SomeValue"));
	});
}

TEST_CASE("CsvProfiler.EndCaptureInTransaction")
{
	SECTION("No Args")
	{
		bool bHit = false;

		FDelegateHandle Handle = FCsvProfiler::Get()->OnCSVProfileEndRequested().AddLambda([&]
		{
			REQUIRE(AutoRTFM::IsCommitting());
			bHit = true;
		});

		{
			FScopedCsvCapture Capture;

			AutoRTFM::Testing::Commit([&]
			{
				FCsvProfiler::Get()->EndCapture();
			});

			FScopedCsvCapture::FinishEndCapture();
		}

		FCsvProfiler::Get()->OnCSVProfileEndRequested().Remove(Handle);

		REQUIRE(bHit);
	}
}
