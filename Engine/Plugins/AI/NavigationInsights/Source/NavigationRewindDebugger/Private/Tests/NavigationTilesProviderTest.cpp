// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "NavigationTilesTrace.h"

#if WITH_DEV_AUTOMATION_TESTS

#include "Algo/AllOf.h"
#include "Containers/StringView.h"
#include "HAL/UnrealMemory.h"
#include "Math/UnrealMathUtility.h"
#include "Misc/AutomationTest.h"
#include "NavMesh/NavigationTileDebug.h"
#include "Trace/Analysis.h"
#include "Trace/DataStream.h"
#include "Trace/OutDataStream.h"
#include "Trace/TraceWriter.h"
#include "TraceServices/Model/AnalysisSession.h"

namespace UE::Navigation::Rewind::GeometryStoreTests
{
	class FTraceBuffer final : public UE::Trace::IInDataStream, public UE::Trace::IOutDataStream
	{
	public:
		virtual int32 Write(void* Data, uint32 Size) override
		{
			Bytes.Append(static_cast<const uint8*>(Data), static_cast<int32>(Size));
			return static_cast<int32>(Size);
		}

		virtual int32 Read(void* Data, uint32 Size) override
		{
			const int32 Count = static_cast<int32>(FMath::Min(Size, uint32(Bytes.Num() - Offset)));
			if (Count > 0)
			{
				FMemory::Memcpy(Data, Bytes.GetData() + Offset, Count);
				Offset += Count;
			}
			return Count;
		}

		virtual void Close() override
		{
		}

	private:
		TArray<uint8> Bytes;
		int32 Offset = 0;
	};

	/** The fields that make two snapshots carry the same tile content. */
	struct FTileContent
	{
		uint64 ContentHash = 42;
		uint64 PolyRefBase = 4096;
		uint16 TopZ = 65535;
		FAnsiStringView Owner = "/Game/Map.Map:PersistentLevel.Link";
	};

	enum class ESnapshotFormat : uint8
	{
		Current,
		/** A TileSnapshot event declared without the ContentHash field; the analyzer reads it as zero. */
		WithoutContentHash
	};

	/** Writes TileSnapshot events in the runtime's wire layout and routes them through the tiles analyzer. */
	class FSnapshotTrace
	{
	public:
		explicit FSnapshotTrace(ESnapshotFormat InFormat)
			: Writer(Stream)
			, Format(InFormat)
		{
			using namespace UE::Trace;
			Writer.Begin();
			FTraceWriterEventDeclarationBuilder& Declaration = Writer.DeclareEvent(ANSITEXTVIEW("NavigationTiles"),
				ANSITEXTVIEW("TileSnapshot"), ETraceWriterEventFlags::ImportantNoSync);
			Declaration.Field(ANSITEXTVIEW("PayloadVersion"), ETraceWriterFieldType::Uint8)
				.Field(ANSITEXTVIEW("RecordingTime"), ETraceWriterFieldType::Float64)
				.Field(ANSITEXTVIEW("NavDataId"), ETraceWriterFieldType::Uint64)
				.Field(ANSITEXTVIEW("TileX"), ETraceWriterFieldType::Int32)
				.Field(ANSITEXTVIEW("TileY"), ETraceWriterFieldType::Int32)
				.Field(ANSITEXTVIEW("Layer"), ETraceWriterFieldType::Int32);
			if (Format == ESnapshotFormat::Current)
			{
				Declaration.Field(ANSITEXTVIEW("ContentHash"), ETraceWriterFieldType::Uint64);
			}
			Declaration.Field(ANSITEXTVIEW("BoundsMin"), ETraceWriterFieldType::Float64 | ETraceWriterFieldType::ArrayFlag)
				.Field(ANSITEXTVIEW("BoundsMax"), ETraceWriterFieldType::Float64 | ETraceWriterFieldType::ArrayFlag)
				.Field(ANSITEXTVIEW("Vertices"), ETraceWriterFieldType::Uint16 | ETraceWriterFieldType::ArrayFlag)
				.Field(ANSITEXTVIEW("PolyVertCounts"), ETraceWriterFieldType::Uint8 | ETraceWriterFieldType::ArrayFlag)
				.Field(ANSITEXTVIEW("PolyIndices"), ETraceWriterFieldType::Uint16 | ETraceWriterFieldType::ArrayFlag)
				.Field(ANSITEXTVIEW("PolyAreas"), ETraceWriterFieldType::Uint8 | ETraceWriterFieldType::ArrayFlag)
				.Field(ANSITEXTVIEW("PolyRefBase"), ETraceWriterFieldType::Uint64)
				.Field(ANSITEXTVIEW("PolyFlags"), ETraceWriterFieldType::Uint16 | ETraceWriterFieldType::ArrayFlag)
				.Field(ANSITEXTVIEW("DetailVertices"), ETraceWriterFieldType::Uint16 | ETraceWriterFieldType::ArrayFlag)
				.Field(ANSITEXTVIEW("PolyDetailVertCounts"), ETraceWriterFieldType::Uint8 | ETraceWriterFieldType::ArrayFlag)
				.Field(ANSITEXTVIEW("PolyDetailTriCounts"), ETraceWriterFieldType::Uint8 | ETraceWriterFieldType::ArrayFlag)
				.Field(ANSITEXTVIEW("DetailTriangles"), ETraceWriterFieldType::Uint8 | ETraceWriterFieldType::ArrayFlag)
				.Field(ANSITEXTVIEW("LinkIds"), ETraceWriterFieldType::Uint64 | ETraceWriterFieldType::ArrayFlag)
				.Field(ANSITEXTVIEW("LinkStarts"), ETraceWriterFieldType::Float64 | ETraceWriterFieldType::ArrayFlag)
				.Field(ANSITEXTVIEW("LinkEnds"), ETraceWriterFieldType::Float64 | ETraceWriterFieldType::ArrayFlag)
				.Field(ANSITEXTVIEW("LinkAreas"), ETraceWriterFieldType::Uint8 | ETraceWriterFieldType::ArrayFlag)
				.Field(ANSITEXTVIEW("LinkFlags"), ETraceWriterFieldType::Uint8 | ETraceWriterFieldType::ArrayFlag)
				.Field(ANSITEXTVIEW("LinkOwners"), ETraceWriterFieldType::Uint8 | ETraceWriterFieldType::ArrayFlag)
				.Field(ANSITEXTVIEW("LinkSecondaryStarts"), ETraceWriterFieldType::Float64 | ETraceWriterFieldType::ArrayFlag)
				.Field(ANSITEXTVIEW("LinkSecondaryEnds"), ETraceWriterFieldType::Float64 | ETraceWriterFieldType::ArrayFlag)
				.Field(ANSITEXTVIEW("PathPinned"), ETraceWriterFieldType::Bool);
			SnapshotId = Declaration.End();
			Writer.SetCurrentThreadImportants();
		}

		void Write(double Time, int32 TileX, bool bPathPinned, const FTileContent& Content)
		{
			const double Min[] = {0., 0., 3.};
			const double Max[] = {10., 10., 4.};
			const uint16 Vertices[] = {0, 0, 0, 65535, 0, 0, 65535, 65535, Content.TopZ};
			const uint8 Counts[] = {3};
			const uint16 Indices[] = {0, 1, 2};
			const uint8 Areas[] = {5};
			const uint16 Flags[] = {17};
			const uint8 NoDetailVertices[] = {0};
			const uint8 TriangleCounts[] = {1};
			const uint8 Triangles[] = {0, 1, 2, 2 | (1 << 2)};
			const uint64 LinkIds[] = {123};
			const double LinkStarts[] = {1., 2., 3.};
			const double LinkEnds[] = {4., 5., 6.};
			const uint8 LinkFlags[] = {static_cast<uint8>(UE::Navigation::ENavigationTileLinkFlags::Bidirectional)};
			TArray<uint8> Owners(reinterpret_cast<const uint8*>(Content.Owner.GetData()), Content.Owner.Len());
			Owners.Add(0);

			uint32 FieldIndex = 0;
			UE::Trace::FTraceWriterEventBuilder& Event = Writer.WriteEvent(SnapshotId);
			Event.Field(FieldIndex++, uint8(UE::Navigation::NavigationTileDebugPayloadVersion));
			Event.Field(FieldIndex++, Time);
			Event.Field(FieldIndex++, uint64(91));
			Event.Field(FieldIndex++, TileX);
			Event.Field(FieldIndex++, int32(3));
			Event.Field(FieldIndex++, int32(0));
			if (Format == ESnapshotFormat::Current)
			{
				Event.Field(FieldIndex++, Content.ContentHash);
			}
			Event.Field(FieldIndex++, MakeArrayView(Min));
			Event.Field(FieldIndex++, MakeArrayView(Max));
			Event.Field(FieldIndex++, MakeArrayView(Vertices));
			Event.Field(FieldIndex++, MakeArrayView(Counts));
			Event.Field(FieldIndex++, MakeArrayView(Indices));
			Event.Field(FieldIndex++, MakeArrayView(Areas));
			Event.Field(FieldIndex++, Content.PolyRefBase);
			Event.Field(FieldIndex++, MakeArrayView(Flags));
			Event.Field(FieldIndex++, TConstArrayView<uint16>());
			Event.Field(FieldIndex++, MakeArrayView(NoDetailVertices));
			Event.Field(FieldIndex++, MakeArrayView(TriangleCounts));
			Event.Field(FieldIndex++, MakeArrayView(Triangles));
			Event.Field(FieldIndex++, MakeArrayView(LinkIds));
			Event.Field(FieldIndex++, MakeArrayView(LinkStarts));
			Event.Field(FieldIndex++, MakeArrayView(LinkEnds));
			Event.Field(FieldIndex++, MakeArrayView(Areas));
			Event.Field(FieldIndex++, MakeArrayView(LinkFlags));
			Event.Field(FieldIndex++, TConstArrayView<uint8>(Owners));
			Event.Field(FieldIndex++, TConstArrayView<double>());
			Event.Field(FieldIndex++, TConstArrayView<double>());
			Event.Field(FieldIndex++, bPathPinned);
			Event.End();
		}

		/** Analyzes every written snapshot and returns the provider events in trace order. */
		TArray<FNavigationStateEvent> Analyze(FNavigationTilesProvider& Provider)
		{
			Writer.End();
			FNavigationTilesAnalyzer Analyzer(Provider);
			UE::Trace::FAnalysisContext Context;
			Context.AddAnalyzer(Analyzer);
			Context.Process(Stream).Wait();
			TArray<FNavigationStateEvent> Events;
			TraceServices::FProviderReadScopeLock Read(Provider);
			uint64 Cursor = 0;
			Provider.ReadEvents(Cursor, [&Events](const FNavigationStateEventRef& Event)
			{
				Events.Add(*Event);
			});
			return Events;
		}

	private:
		FTraceBuffer Stream;
		UE::Trace::FTraceWriter Writer;
		ESnapshotFormat Format;
		uint32 SnapshotId = 0;
	};
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FNavigationPolygonBandwidthWindowTest,
	"System.Navigation.Insights.Rewind.Polygons.BandwidthWindow",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FNavigationPolygonBandwidthWindowTest::RunTest(const FString& Parameters)
{
	FNavigationTilesProvider Provider;
	const auto AppendAndExpect = [this, &Provider](double Time, uint64 Kilobytes, double Expected)
	{
		FNavigationStateEvent Event;
		Event.Time = Time;
		TSharedRef<FNavigationTilePolygons> Polygons = MakeShared<FNavigationTilePolygons>();
		Polygons->PayloadBytes = Kilobytes * 1024;
		Event.SetPolygons(Polygons);
		{
			TraceServices::FProviderEditScopeLock Edit(Provider);
			Provider.Append(MoveTemp(Event));
		}
		TraceServices::FProviderReadScopeLock Read(Provider);
		TestEqual(TEXT("Accepted bytes in the inclusive one-second timestamp window"), Provider.GetKBPerSecond(), Expected);
	};
	AppendAndExpect(0., 1, 1.);
	AppendAndExpect(1., 2, 3.);
	{
		TraceServices::FProviderEditScopeLock Edit(Provider);
		FNavigationStateEvent Removal;
		Removal.Time = -100.;
		Removal.TileState = ENavigationTileState::Removed;
		Provider.Append(MoveTemp(Removal));
	}
	AppendAndExpect(1., 4, 7.);
	AppendAndExpect(2., 8, 14.);
	AppendAndExpect(0.5, 16, 17.);
	AppendAndExpect(1.5, 32, 54.);
	AppendAndExpect(4., 64, 64.);
	AppendAndExpect(1., 128, 151.);
	AppendAndExpect(2., 256, 430.);
	TraceServices::FProviderReadScopeLock Read(Provider);
	TestEqual(TEXT("Every accepted snapshot contributes once"), Provider.GetTilesReceived(), uint64(9));
	TestEqual(TEXT("Cumulative bytes include delayed snapshots"), Provider.GetBytesReceived(), uint64(511 * 1024));
	uint64 Cursor = 0;
	uint64 EventsRead = 0;
	Provider.ReadEvents(Cursor, [&EventsRead](const FNavigationStateEventRef& Event)
	{
		++EventsRead;
	});
	TestEqual(TEXT("Statistics retain all snapshots and the interleaved removal"), EventsRead, uint64(10));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FNavigationPolygonBandwidthDenseTest,
	"System.Navigation.Insights.Rewind.Polygons.DenseBandwidthAccounting",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FNavigationPolygonBandwidthDenseTest::RunTest(const FString& Parameters)
{
	constexpr int32 SnapshotCount = 4096;
	constexpr bool SameTimeCases[] = {true, false};
	for (const bool bSameTime : SameTimeCases)
	{
		FNavigationTilesProvider Provider;
		{
			TraceServices::FProviderEditScopeLock Edit(Provider);
			for (int32 SnapshotIndex = 0; SnapshotIndex < SnapshotCount; ++SnapshotIndex)
			{
				const double Time = bSameTime ? 1. : static_cast<double>(SnapshotIndex) / (2 * SnapshotCount);
				FNavigationStateEvent Event;
				Event.Time = Time;
				TSharedRef<FNavigationTilePolygons> Polygons = MakeShared<FNavigationTilePolygons>();
				Polygons->PayloadBytes = 1024;
				Event.SetPolygons(Polygons);
				Provider.Append(MoveTemp(Event));
				FNavigationStateEvent Settings;
				Settings.Time = Time;
				Settings.Kind = ENavigationRecordKind::Info;
				Provider.Append(MoveTemp(Settings));
			}
		}
		TraceServices::FProviderReadScopeLock Read(Provider);
		TestEqual(TEXT("Dense snapshots retain the exact byte total"), Provider.GetKBPerSecond(), double(SnapshotCount));
		if (bSameTime)
		{
			TestTrue(TEXT("A same-time burst uses bounded timestamp-index work"),
				Provider.GetBandwidthNodeVisits() <= uint64(3 * SnapshotCount));
		}
		else
		{
			TestTrue(TEXT("Distinct timestamps use bounded tree walks rather than prior event visits"),
				Provider.GetBandwidthNodeVisits() <= uint64(64 * SnapshotCount));
		}
	}
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FNavigationPolygonBandwidthPermutationTest,
	"System.Navigation.Insights.Rewind.Polygons.OutOfOrderBandwidthAccounting",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FNavigationPolygonBandwidthPermutationTest::RunTest(const FString& Parameters)
{
	FNavigationTilesProvider Provider;
	constexpr int32 TimestampCount = 256;
	TArray<uint64> BytesAtTime;
	BytesAtTime.SetNumZeroed(TimestampCount);
	for (int32 AppendIndex = 0; AppendIndex < TimestampCount; ++AppendIndex)
	{
		const int32 TimestampIndex = (AppendIndex * 73) % TimestampCount;
		FNavigationStateEvent Event;
		Event.Time = static_cast<double>(TimestampIndex) / 128.;
		TSharedRef<FNavigationTilePolygons> Polygons = MakeShared<FNavigationTilePolygons>();
		Polygons->PayloadBytes = uint64(TimestampIndex + 1) * 64;
		BytesAtTime[TimestampIndex] = Polygons->PayloadBytes;
		Event.SetPolygons(Polygons);
		{
			TraceServices::FProviderEditScopeLock Edit(Provider);
			Provider.Append(MoveTemp(Event));
		}
		uint64 ExpectedBytes = 0;
		for (int32 WindowIndex = FMath::Max(0, TimestampIndex - 128); WindowIndex <= TimestampIndex; ++WindowIndex)
		{
			ExpectedBytes += BytesAtTime[WindowIndex];
		}
		TraceServices::FProviderReadScopeLock Read(Provider);
		TestEqual(TEXT("Every delayed append excludes future timestamps and includes both window boundaries"),
			Provider.GetKBPerSecond(), static_cast<double>(ExpectedBytes) / 1024.);
	}
	TraceServices::FProviderReadScopeLock Read(Provider);
	TestTrue(TEXT("Arbitrary insertion order retains bounded tree walks"),
		Provider.GetBandwidthNodeVisits() <= uint64(64 * TimestampCount));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FNavigationGeometryStoreDuplicateTest,
	"System.Navigation.Insights.Rewind.Polygons.GeometryStore.DuplicateSharesPayload",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FNavigationGeometryStoreDuplicateTest::RunTest(const FString& Parameters)
{
	using namespace UE::Navigation::Rewind::GeometryStoreTests;
	FSnapshotTrace Trace(ESnapshotFormat::Current);
	const FTileContent Content;
	Trace.Write(1., 2, false, Content);
	Trace.Write(2., 5, true, Content);
	FNavigationTilesProvider Provider;
	const TArray<FNavigationStateEvent> Events = Trace.Analyze(Provider);
	if (!TestEqual(TEXT("Both snapshots become provider events"), Events.Num(), 2)
		|| !TestTrue(TEXT("Both snapshots decode"), Events[0].GetPolygonsPtr() != nullptr && Events[1].GetPolygonsPtr() != nullptr))
	{
		return false;
	}

	TestTrue(TEXT("Identical bytes share one decoded payload"), Events[0].GetPolygonsPtr() == Events[1].GetPolygonsPtr());
	TestEqual(TEXT("Each event keeps its own time"), Events[1].Time, 2.);
	TestEqual(TEXT("Each event keeps its own tile"), Events[1].Tile.X, 5);
	TestTrue(TEXT("Each event keeps its own pin state"), !Events[0].bPathPinned && Events[1].bPathPinned);
	TestEqual(TEXT("The shared payload keeps the link owner"), Events[1].GetPolygonsPtr()->Links[0].OwnerPath,
		FString(TEXT("/Game/Map.Map:PersistentLevel.Link")));
	TraceServices::FProviderReadScopeLock Read(Provider);
	TestEqual(TEXT("One payload is stored"), Provider.GetStoredGeometryCount(), uint64(1));
	TestEqual(TEXT("The duplicate reuses it"), Provider.GetReusedGeometryCount(), uint64(1));
	TestEqual(TEXT("Every snapshot still counts as received"), Provider.GetTilesReceived(), uint64(2));
	TestEqual(TEXT("Received bytes count both snapshots"), Provider.GetBytesReceived(), 2 * Events[0].GetPolygonsPtr()->PayloadBytes);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FNavigationGeometryStoreResolveTest,
	"System.Navigation.Insights.Rewind.Polygons.GeometryStore.LaterSnapshotResolves",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FNavigationGeometryStoreResolveTest::RunTest(const FString& Parameters)
{
	using namespace UE::Navigation::Rewind::GeometryStoreTests;
	FSnapshotTrace Trace(ESnapshotFormat::Current);
	FTileContent First;
	FTileContent Rebuilt;
	Rebuilt.ContentHash = 77;
	Rebuilt.TopZ = 0;
	Trace.Write(1., 2, false, First);
	Trace.Write(2., 2, false, Rebuilt);
	Trace.Write(3., 2, false, First);
	FNavigationTilesProvider Provider;
	const TArray<FNavigationStateEvent> Events = Trace.Analyze(Provider);
	if (!TestEqual(TEXT("All snapshots become provider events"), Events.Num(), 3)
		|| !TestTrue(TEXT("All snapshots decode"), Events[0].GetPolygonsPtr() && Events[1].GetPolygonsPtr() && Events[2].GetPolygonsPtr()))
	{
		return false;
	}

	TestTrue(TEXT("Returning to earlier content resolves to the first payload"), Events[2].GetPolygonsPtr() == Events[0].GetPolygonsPtr());
	TestTrue(TEXT("Different content keeps its own payload"), Events[1].GetPolygonsPtr() != Events[0].GetPolygonsPtr());
	TestEqual(TEXT("The rebuilt payload decodes its own vertices"), Events[1].GetPolygonsPtr()->Vertices[2].Z, 3.);
	TestEqual(TEXT("The resolved payload keeps the first vertices"), Events[2].GetPolygonsPtr()->Vertices[2].Z, 4.);
	TraceServices::FProviderReadScopeLock Read(Provider);
	TestEqual(TEXT("Two payloads are stored"), Provider.GetStoredGeometryCount(), uint64(2));
	TestEqual(TEXT("One snapshot reuses a stored payload"), Provider.GetReusedGeometryCount(), uint64(1));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FNavigationGeometryStoreCollisionTest,
	"System.Navigation.Insights.Rewind.Polygons.GeometryStore.CollisionDoesNotAlias",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FNavigationGeometryStoreCollisionTest::RunTest(const FString& Parameters)
{
	using namespace UE::Navigation::Rewind::GeometryStoreTests;
	FSnapshotTrace Trace(ESnapshotFormat::Current);
	FTileContent Contents[4];
	Contents[1].TopZ = 0;
	Contents[2].PolyRefBase = 8192;
	Contents[3].Owner = "/Game/Map.Map:PersistentLevel.OtherLink";
	for (const FTileContent& Content : Contents)
	{
		Trace.Write(1., 2, false, Content);
	}
	FNavigationTilesProvider Provider;
	const TArray<FNavigationStateEvent> Events = Trace.Analyze(Provider);
	if (!TestEqual(TEXT("All colliding snapshots become provider events"), Events.Num(), 4)
		|| !TestTrue(TEXT("All colliding snapshots decode"), Algo::AllOf(Events, [](const FNavigationStateEvent& Event)
		{
			return Event.GetPolygonsPtr() != nullptr;
		})))
	{
		return false;
	}

	for (int32 Index = 0; Index < Events.Num(); ++Index)
	{
		for (int32 OtherIndex = Index + 1; OtherIndex < Events.Num(); ++OtherIndex)
		{
			TestTrue(FString::Printf(TEXT("Snapshot %d and %d share a ContentHash but not a payload"), Index, OtherIndex),
				Events[Index].GetPolygonsPtr() != Events[OtherIndex].GetPolygonsPtr());
		}
		TestEqual(TEXT("Every collision keeps the recorder hash"), Events[Index].GetPolygonsPtr()->ContentHash, uint64(42));
	}
	TestEqual(TEXT("Different vertices decode their own heights"), Events[1].GetPolygonsPtr()->Vertices[2].Z, 3.);
	TestEqual(TEXT("Different polygon refs stay distinct"), Events[2].GetPolygonsPtr()->PolyRefBase, uint64(8192));
	TestEqual(TEXT("Different link owners stay distinct"), Events[3].GetPolygonsPtr()->Links[0].OwnerPath,
		FString(TEXT("/Game/Map.Map:PersistentLevel.OtherLink")));
	TraceServices::FProviderReadScopeLock Read(Provider);
	TestEqual(TEXT("Every colliding payload is stored"), Provider.GetStoredGeometryCount(), uint64(4));
	TestEqual(TEXT("No collision reuses a payload"), Provider.GetReusedGeometryCount(), uint64(0));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FNavigationGeometryStoreOldFormatTest,
	"System.Navigation.Insights.Rewind.Polygons.GeometryStore.OldFormatDecodes",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FNavigationGeometryStoreOldFormatTest::RunTest(const FString& Parameters)
{
	using namespace UE::Navigation::Rewind::GeometryStoreTests;
	FSnapshotTrace Trace(ESnapshotFormat::WithoutContentHash);
	const FTileContent Content;
	FTileContent OtherVertices;
	OtherVertices.TopZ = 0;
	Trace.Write(1., 2, false, Content);
	Trace.Write(2., 2, false, OtherVertices);
	Trace.Write(3., 2, false, Content);
	FNavigationTilesProvider Provider;
	const TArray<FNavigationStateEvent> Events = Trace.Analyze(Provider);
	if (!TestEqual(TEXT("Snapshots without a content hash become provider events"), Events.Num(), 3)
		|| !TestTrue(TEXT("Snapshots without a content hash decode"),
			Events[0].GetPolygonsPtr() && Events[1].GetPolygonsPtr() && Events[2].GetPolygonsPtr()))
	{
		return false;
	}

	TestEqual(TEXT("A missing content hash reads as zero"), Events[0].GetPolygonsPtr()->ContentHash, uint64(0));
	TestEqual(TEXT("The old format keeps vertices"), Events[0].GetPolygonsPtr()->Vertices[2].Z, 4.);
	TestEqual(TEXT("The old format keeps links"), Events[0].GetPolygonsPtr()->Links.Num(), 1);
	TestTrue(TEXT("The digest still separates different content"), Events[1].GetPolygonsPtr() != Events[0].GetPolygonsPtr());
	TestTrue(TEXT("The digest still shares identical content"), Events[2].GetPolygonsPtr() == Events[0].GetPolygonsPtr());
	TraceServices::FProviderReadScopeLock Read(Provider);
	TestEqual(TEXT("No old-format snapshot is rejected"), Provider.GetRejectedPayloads(), uint64(0));
	TestEqual(TEXT("Two payloads are stored"), Provider.GetStoredGeometryCount(), uint64(2));
	return true;
}

#endif
