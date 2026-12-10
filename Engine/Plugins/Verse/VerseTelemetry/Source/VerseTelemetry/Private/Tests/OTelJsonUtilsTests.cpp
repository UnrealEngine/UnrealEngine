// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "CoreTypes.h"

#if WITH_DEV_AUTOMATION_TESTS

#include "Containers/UnrealString.h"
#include "Containers/Utf8String.h"
#include "Dom/JsonObject.h"
#include "Math/NumericLimits.h"
#include "Misc/AutomationTest.h"
#include "Misc/Char.h"
#include "Misc/Guid.h"
#include "OpenTelemetry/OTelJsonUtils.h"
#include "Serialization/JsonReader.h"
#include "Serialization/JsonSerializer.h"
#include "VerseTelemetryRecord.h"
#include <limits>

namespace UE::VerseTelemetry::Tests
{
	const FString VersePath = TEXT("/creator@fortnite.com/MyIsland/kills_channel");
	const FString InstrumentName = TEXT("creator_at_fortnite.com/MyIsland/kills_channel");

	constexpr int64 TestTimeUnixNano = 1700000000000000000;

	const FString ScopeAttributes =
		TEXT("{\"key\":\"telemetry_scope.kind\",\"value\":{\"stringValue\":\"player\"}},")
		TEXT("{\"key\":\"telemetry_scope.id\",\"value\":{\"stringValue\":\"p1\"}}");

	const FString Resource = TEXT("{\"attributes\":[{\"key\":\"service.name\",\"value\":{\"stringValue\":\"test_service\"}}]}");
	const FString Scope = TEXT("{\"name\":\"/UnrealEngine.com/Telemetry\"}");

	FVerseTelemetryRecord MakeTestRecord(EVerseTelemetryInstrument Instrument, int64 TimeUnixNano = TestTimeUnixNano)
	{
		FVerseTelemetryRecord Record;
		Record.Instrument = Instrument;
		Record.InstrumentName = VersePath;
		Record.TimeUnixNano = TimeUnixNano;
		Record.ScopeKind = TEXT("player");
		Record.ScopeId = TEXT("p1");
		Record.ServiceName = TEXT("test_service");
		Record.InstrumentationScopeName = TEXT("/UnrealEngine.com/Telemetry");
		return Record;
	}

	FVerseTelemetryRecord MakeIntRecord(EVerseTelemetryInstrument Instrument, int64 Value, int64 TimeUnixNano = TestTimeUnixNano)
	{
		FVerseTelemetryRecord Record = MakeTestRecord(Instrument, TimeUnixNano);
		Record.Value.Emplace<int64>(Value);
		return Record;
	}

	FVerseTelemetryRecord MakeDoubleRecord(EVerseTelemetryInstrument Instrument, double Value, int64 TimeUnixNano = TestTimeUnixNano)
	{
		FVerseTelemetryRecord Record = MakeTestRecord(Instrument, TimeUnixNano);
		Record.Value.Emplace<double>(Value);
		return Record;
	}

	// Whether an instrument name is the expected name followed by the hash of a Verse path: '_' and 8 hex digits
	bool HasPathHashSuffix(const FString& Name, const FString& ExpectedName)
	{
		constexpr int32 HashDigits = 8;
		if (Name.Len() != ExpectedName.Len() + 1 + HashDigits || !Name.StartsWith(ExpectedName + TEXT("_"), ESearchCase::CaseSensitive))
		{
			return false;
		}

		for (const TCHAR Ch : Name.RightChop(Name.Len() - HashDigits))
		{
			if (!FChar::IsHexDigit(Ch))
			{
				return false;
			}
		}
		return true;
	}

	FString MakeTimeFields(int64 TimeUnixNano)
	{
		return FString::Printf(TEXT("\"timeUnixNano\":\"%lld\""), TimeUnixNano);
	}

	FString MakeTimeFields(int64 StartTimeUnixNano, int64 TimeUnixNano)
	{
		return FString::Printf(TEXT("\"startTimeUnixNano\":\"%lld\",\"timeUnixNano\":\"%lld\""), StartTimeUnixNano, TimeUnixNano);
	}

	// A data point from MakeTestRecord, with the given time and value fields
	FString MakeExpectedDataPoint(const FString& TimeFields, const FString& ValueFields, const FString& ExtraAttributes = FString())
	{
		return TEXT("{\"attributes\":[") + ScopeAttributes + ExtraAttributes + TEXT("],") + TimeFields + TEXT(",") + ValueFields + TEXT("}");
	}

	FString MakeExpectedMetricsLine(const FString& MetricDataField, const FString& MetricFields, const FString& DataPoint)
	{
		return TEXT("{\"resourceMetrics\":[{\"resource\":") + Resource + TEXT(",\"scopeMetrics\":[{\"scope\":") + Scope
			+ TEXT(",\"metrics\":[{\"name\":\"") + InstrumentName + TEXT("\",\"") + MetricDataField + TEXT("\":{") + MetricFields
			+ TEXT("\"dataPoints\":[") + DataPoint + TEXT("]}}]}]}]}");
	}

	FString MakeExpectedSumLine(int32 AggregationTemporality, bool bIsMonotonic, const FString& DataPoint)
	{
		return MakeExpectedMetricsLine(TEXT("sum"),
			FString::Printf(TEXT("\"aggregationTemporality\":%d,\"isMonotonic\":%s,"), AggregationTemporality, bIsMonotonic ? TEXT("true") : TEXT("false")),
			DataPoint);
	}

	FString MakeExpectedHistogramLine(const FString& DataPoint)
	{
		return MakeExpectedMetricsLine(TEXT("exponentialHistogram"), TEXT("\"aggregationTemporality\":1,"), DataPoint);
	}

	FString MakeExpectedLogsLine(const FString& LogRecord)
	{
		return TEXT("{\"resourceLogs\":[{\"resource\":") + Resource + TEXT(",\"scopeLogs\":[{\"scope\":") + Scope
			+ TEXT(",\"logRecords\":[") + LogRecord + TEXT("]}]}]}");
	}

	// Checks a serialized record is exactly the expected line, and that the line is valid JSON
	void TestLine(FAutomationTestBase& Test, const TCHAR* What, const FUtf8String& Json, const FString& Expected)
	{
		const FString Line(*Json);
		Test.TestEqual(What, Line, Expected);

		TSharedPtr<FJsonObject> Parsed;
		Test.TestTrue(*FString::Printf(TEXT("%s parses as JSON"), What),
			FJsonSerializer::Deserialize(TJsonReaderFactory<>::Create(Line), Parsed) && Parsed.IsValid());
	}

	void TestOtlpJson(FAutomationTestBase& Test, const TCHAR* What, const FVerseTelemetryRecord& Record, const FString& Expected)
	{
		TestLine(Test, What, UE::OpenTelemetry::ToOtlpJson(Record), Expected);
	}

	// The zeroCount and bucket fields of a histogram sample's output, or an empty string if the sample was dropped
	FString GetHistogramBucketFields(double Value)
	{
		const FString Line(*UE::OpenTelemetry::ToOtlpJson(MakeDoubleRecord(EVerseTelemetryInstrument::Histogram, Value)));
		const int32 BucketsStart = Line.Find(TEXT("\"zeroCount\""));
		const int32 BucketsEnd = Line.Find(TEXT(",\"min\""));
		return BucketsStart != INDEX_NONE && BucketsEnd != INDEX_NONE ? Line.Mid(BucketsStart, BucketsEnd - BucketsStart) : FString();
	}
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FVerseTelemetryOtlpJsonInstrumentsTest,
	"System.Verse.Telemetry.OtlpJson.Instruments",
	EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::EngineFilter)

bool FVerseTelemetryOtlpJsonInstrumentsTest::RunTest(const FString& Parameters)
{
	using namespace UE::VerseTelemetry::Tests;

	TestOtlpJson(*this, TEXT("Counter"), MakeIntRecord(EVerseTelemetryInstrument::Counter, 3),
		MakeExpectedSumLine(1, true, MakeExpectedDataPoint(MakeTimeFields(TestTimeUnixNano), TEXT("\"asInt\":\"3\""))));

	TestOtlpJson(*this, TEXT("UpDownCounter"), MakeIntRecord(EVerseTelemetryInstrument::UpDownCounter, -3),
		MakeExpectedSumLine(1, false, MakeExpectedDataPoint(MakeTimeFields(TestTimeUnixNano), TEXT("\"asInt\":\"-3\""))));

	TestOtlpJson(*this, TEXT("Gauge"), MakeDoubleRecord(EVerseTelemetryInstrument::Gauge, 2.5),
		MakeExpectedMetricsLine(TEXT("gauge"), FString(), MakeExpectedDataPoint(MakeTimeFields(TestTimeUnixNano), TEXT("\"asDouble\":2.5"))));

	TestOtlpJson(*this, TEXT("Histogram"), MakeDoubleRecord(EVerseTelemetryInstrument::Histogram, 2.5),
		MakeExpectedHistogramLine(MakeExpectedDataPoint(MakeTimeFields(TestTimeUnixNano),
			TEXT("\"count\":\"1\",\"sum\":2.5,\"scale\":8,\"zeroCount\":\"0\",\"positive\":{\"offset\":338,\"bucketCounts\":[\"1\"]},")
			TEXT("\"min\":2.5,\"max\":2.5"))));

	{
		FVerseTelemetryRecord Record = MakeTestRecord(EVerseTelemetryInstrument::Event);
		Record.SeverityNumber = 9;
		Record.SeverityText = TEXT("INFO");
		Record.LogRecordUid = FGuid(1, 2, 3, 4);
		TestOtlpJson(*this, TEXT("Event"), Record, MakeExpectedLogsLine(
			TEXT("{\"timeUnixNano\":\"1700000000000000000\",\"severityNumber\":9,\"severityText\":\"INFO\",\"eventName\":\"") + InstrumentName
			+ TEXT("\",\"attributes\":[") + ScopeAttributes
			+ TEXT(",{\"key\":\"log.record.uid\",\"value\":{\"stringValue\":\"00000001-0000-0002-0000-000300000004\"}}]}")));
	}

	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FVerseTelemetryOtlpJsonEdgeValuesTest,
	"System.Verse.Telemetry.OtlpJson.EdgeValues",
	EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::EngineFilter)

bool FVerseTelemetryOtlpJsonEdgeValuesTest::RunTest(const FString& Parameters)
{
	using namespace UE::VerseTelemetry::Tests;

	const double NaN = std::numeric_limits<double>::quiet_NaN();
	const double Infinity = std::numeric_limits<double>::infinity();

	{
		FVerseTelemetryRecord Record = MakeIntRecord(EVerseTelemetryInstrument::Counter, 1);
		Record.Attributes.Add({ TEXT("int_max"), FVerseTelemetryAttributeValue(TInPlaceType<int64>(), TNumericLimits<int64>::Max()) });
		Record.Attributes.Add({ TEXT("int_min"), FVerseTelemetryAttributeValue(TInPlaceType<int64>(), TNumericLimits<int64>::Lowest()) });
		Record.Attributes.Add({ TEXT("nan"), FVerseTelemetryAttributeValue(TInPlaceType<double>(), NaN) });
		Record.Attributes.Add({ TEXT("inf"), FVerseTelemetryAttributeValue(TInPlaceType<double>(), Infinity) });
		Record.Attributes.Add({ TEXT("neg_inf"), FVerseTelemetryAttributeValue(TInPlaceType<double>(), -Infinity) });
		Record.Attributes.Add({ TEXT("finite"), FVerseTelemetryAttributeValue(TInPlaceType<double>(), -0.5) });

		const FString ExtraAttributes =
			TEXT(",{\"key\":\"int_max\",\"value\":{\"intValue\":\"9223372036854775807\"}}")
			TEXT(",{\"key\":\"int_min\",\"value\":{\"intValue\":\"-9223372036854775808\"}}")
			TEXT(",{\"key\":\"nan\",\"value\":{\"doubleValue\":\"NaN\"}}")
			TEXT(",{\"key\":\"inf\",\"value\":{\"doubleValue\":\"Infinity\"}}")
			TEXT(",{\"key\":\"neg_inf\",\"value\":{\"doubleValue\":\"-Infinity\"}}")
			TEXT(",{\"key\":\"finite\",\"value\":{\"doubleValue\":-0.5}}");

		TestOtlpJson(*this, TEXT("Edge attribute values"), Record,
			MakeExpectedSumLine(1, true, MakeExpectedDataPoint(MakeTimeFields(TestTimeUnixNano), TEXT("\"asInt\":\"1\""), ExtraAttributes)));
	}

	TestOtlpJson(*this, TEXT("NaN gauge"), MakeDoubleRecord(EVerseTelemetryInstrument::Gauge, NaN),
		MakeExpectedMetricsLine(TEXT("gauge"), FString(), MakeExpectedDataPoint(MakeTimeFields(TestTimeUnixNano), TEXT("\"asDouble\":\"NaN\""))));

	TestOtlpJson(*this, TEXT("-Infinity gauge"), MakeDoubleRecord(EVerseTelemetryInstrument::Gauge, -Infinity),
		MakeExpectedMetricsLine(TEXT("gauge"), FString(), MakeExpectedDataPoint(MakeTimeFields(TestTimeUnixNano), TEXT("\"asDouble\":\"-Infinity\""))));

	// Only the first dropped sample in the process logs a warning
	AddExpectedMessage(TEXT("isn't finite"), ELogVerbosity::Warning, EAutomationExpectedMessageFlags::Contains, -1, false);
	TestTrue(TEXT("Infinity histogram is dropped"), UE::OpenTelemetry::ToOtlpJson(MakeDoubleRecord(EVerseTelemetryInstrument::Histogram, Infinity)).IsEmpty());
	TestTrue(TEXT("NaN histogram is dropped"), UE::OpenTelemetry::ToOtlpJson(MakeDoubleRecord(EVerseTelemetryInstrument::Histogram, NaN)).IsEmpty());

	TestOtlpJson(*this, TEXT("Negative histogram has negative buckets and no sum"), MakeDoubleRecord(EVerseTelemetryInstrument::Histogram, -2.5),
		MakeExpectedHistogramLine(MakeExpectedDataPoint(MakeTimeFields(TestTimeUnixNano),
			TEXT("\"count\":\"1\",\"scale\":8,\"zeroCount\":\"0\",\"negative\":{\"offset\":338,\"bucketCounts\":[\"1\"]},")
			TEXT("\"min\":-2.5,\"max\":-2.5"))));

	TestOtlpJson(*this, TEXT("Zero histogram uses the zero bucket"), MakeDoubleRecord(EVerseTelemetryInstrument::Histogram, 0.0),
		MakeExpectedHistogramLine(MakeExpectedDataPoint(MakeTimeFields(TestTimeUnixNano),
			TEXT("\"count\":\"1\",\"sum\":0,\"scale\":8,\"zeroCount\":\"1\",\"min\":0,\"max\":0"))));

	// Buckets are upper-inclusive, so a power of two is the last value in the bucket below 2^Scale * log2(value)
	TestEqual(TEXT("Bucket of 1"), GetHistogramBucketFields(1.0), FString(TEXT("\"zeroCount\":\"0\",\"positive\":{\"offset\":-1,\"bucketCounts\":[\"1\"]}")));
	TestEqual(TEXT("Bucket of 4"), GetHistogramBucketFields(4.0), FString(TEXT("\"zeroCount\":\"0\",\"positive\":{\"offset\":511,\"bucketCounts\":[\"1\"]}")));
	TestEqual(TEXT("Bucket of 0.5"), GetHistogramBucketFields(0.5), FString(TEXT("\"zeroCount\":\"0\",\"positive\":{\"offset\":-257,\"bucketCounts\":[\"1\"]}")));
	TestEqual(TEXT("Bucket just above 4"), GetHistogramBucketFields(4.000001), FString(TEXT("\"zeroCount\":\"0\",\"positive\":{\"offset\":512,\"bucketCounts\":[\"1\"]}")));
	TestEqual(TEXT("Bucket of the smallest subnormal"), GetHistogramBucketFields(std::numeric_limits<double>::denorm_min()),
		FString(TEXT("\"zeroCount\":\"0\",\"positive\":{\"offset\":-274945,\"bucketCounts\":[\"1\"]}")));

	{
		// The uid is unassigned, as in the OTLP/JSON returned to Verse before commit
		FVerseTelemetryRecord Record = MakeTestRecord(EVerseTelemetryInstrument::Event);
		TestOtlpJson(*this, TEXT("Event without severity or uid"), Record, MakeExpectedLogsLine(
			TEXT("{\"timeUnixNano\":\"1700000000000000000\",\"eventName\":\"") + InstrumentName
			+ TEXT("\",\"attributes\":[") + ScopeAttributes + TEXT("]}")));
	}

	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FVerseTelemetryOtlpJsonInstrumentNameTest,
	"System.Verse.Telemetry.OtlpJson.InstrumentName",
	EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::EngineFilter)

bool FVerseTelemetryOtlpJsonInstrumentNameTest::RunTest(const FString& Parameters)
{
	using UE::OpenTelemetry::MakeInstrumentName;
	using UE::VerseTelemetry::Tests::HasPathHashSuffix;

	TestEqual(TEXT("Verse path"), MakeInstrumentName(TEXT("/creator@fortnite.com/MyIsland/kills_channel")),
		FString(TEXT("creator_at_fortnite.com/MyIsland/kills_channel")));
	TestEqual(TEXT("Domain without '@'"), MakeInstrumentName(TEXT("/UnrealEngine.com/Telemetry/my-channel")),
		FString(TEXT("UnrealEngine.com/Telemetry/my-channel")));
	TestEqual(TEXT("\"_at_\" outside the domain"), MakeInstrumentName(TEXT("/creator@fortnite.com/MyIsland/kills_at_start")),
		FString(TEXT("creator_at_fortnite.com/MyIsland/kills_at_start")));
	TestEqual(TEXT("Other invalid characters"), MakeInstrumentName(TEXT("my channel:1")), FString(TEXT("my_channel_1")));

	// Names that could match another Verse path's
	TestTrue(TEXT("Leading digit"), HasPathHashSuffix(MakeInstrumentName(TEXT("/123gamer@fortnite.com/X")), TEXT("v123gamer_at_fortnite.com/X")));
	TestTrue(TEXT("Leading underscore"), HasPathHashSuffix(MakeInstrumentName(TEXT("/_x@fortnite.com/X")), TEXT("v_x_at_fortnite.com/X")));
	TestTrue(TEXT("\"_at_\" in the domain"), HasPathHashSuffix(MakeInstrumentName(TEXT("/a_at_b.com/X")), TEXT("a_at_b.com/X")));
	TestTrue(TEXT("Empty"), HasPathHashSuffix(MakeInstrumentName(TEXT("")), TEXT("v")));
	TestEqual(TEXT("Hashed name is stable"), MakeInstrumentName(TEXT("/1x@fortnite.com/X")), MakeInstrumentName(TEXT("/1x@fortnite.com/X")));
	TestNotEqual(TEXT("Added 'v' stays distinct"), MakeInstrumentName(TEXT("/1x@fortnite.com/X")), MakeInstrumentName(TEXT("/v1x@fortnite.com/X")));
	TestNotEqual(TEXT("'@' stays distinct from \"_at_\""), MakeInstrumentName(TEXT("/a@b.com/X")), MakeInstrumentName(TEXT("/a_at_b.com/X")));

	const FString LongPath = TEXT("/creator@fortnite.com/") + FString::ChrN(300, TEXT('a'));
	const FString OtherLongPath = TEXT("/creator@fortnite.com/") + FString::ChrN(299, TEXT('a')) + TEXT("b");
	const FString LongName = MakeInstrumentName(LongPath);
	TestEqual(TEXT("Long name is capped"), LongName.Len(), 255);
	TestEqual(TEXT("Long name is stable"), MakeInstrumentName(LongPath), LongName);
	TestNotEqual(TEXT("Long names differing after the cap stay distinct"), MakeInstrumentName(OtherLongPath), LongName);

	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FVerseTelemetryOtlpJsonSessionTest,
	"System.Verse.Telemetry.OtlpJson.Session",
	EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::EngineFilter)

bool FVerseTelemetryOtlpJsonSessionTest::RunTest(const FString& Parameters)
{
	using namespace UE::VerseTelemetry::Tests;
	using UE::OpenTelemetry::FOtlpSessionSerializer;

	constexpr int64 SessionStart = 1000;

	{
		FOtlpSessionSerializer Serializer;
		Serializer.BeginSession(SessionStart);
		TestLine(*this, TEXT("First counter point starts at the session start"),
			Serializer.ToOtlpJson(MakeIntRecord(EVerseTelemetryInstrument::Counter, 3, 2000)),
			MakeExpectedSumLine(1, true, MakeExpectedDataPoint(MakeTimeFields(1000, 2000), TEXT("\"asInt\":\"3\""))));
		TestLine(*this, TEXT("Next counter point starts at the previous one"),
			Serializer.ToOtlpJson(MakeIntRecord(EVerseTelemetryInstrument::Counter, 2, 3000)),
			MakeExpectedSumLine(1, true, MakeExpectedDataPoint(MakeTimeFields(2000, 3000), TEXT("\"asInt\":\"2\""))));
		TestLine(*this, TEXT("Point at the same time moves 1ns later"),
			Serializer.ToOtlpJson(MakeIntRecord(EVerseTelemetryInstrument::Counter, 1, 3000)),
			MakeExpectedSumLine(1, true, MakeExpectedDataPoint(MakeTimeFields(3000, 3001), TEXT("\"asInt\":\"1\""))));

		Serializer.BeginSession(5000);
		TestLine(*this, TEXT("New session forgets the series"),
			Serializer.ToOtlpJson(MakeIntRecord(EVerseTelemetryInstrument::Counter, 4, 6000)),
			MakeExpectedSumLine(1, true, MakeExpectedDataPoint(MakeTimeFields(5000, 6000), TEXT("\"asInt\":\"4\""))));
		TestLine(*this, TEXT("Point before the session start starts at its own time"),
			Serializer.ToOtlpJson(MakeIntRecord(EVerseTelemetryInstrument::UpDownCounter, 4, 4000)),
			MakeExpectedSumLine(2, false, MakeExpectedDataPoint(MakeTimeFields(4000, 4000), TEXT("\"asInt\":\"4\""))));
	}

	{
		FOtlpSessionSerializer Serializer;
		Serializer.BeginSession(SessionStart);
		TestLine(*this, TEXT("Up/down counter is cumulative"),
			Serializer.ToOtlpJson(MakeIntRecord(EVerseTelemetryInstrument::UpDownCounter, 5, 2000)),
			MakeExpectedSumLine(2, false, MakeExpectedDataPoint(MakeTimeFields(1000, 2000), TEXT("\"asInt\":\"5\""))));
		TestLine(*this, TEXT("Up/down counter total keeps its start"),
			Serializer.ToOtlpJson(MakeIntRecord(EVerseTelemetryInstrument::UpDownCounter, -7, 3000)),
			MakeExpectedSumLine(2, false, MakeExpectedDataPoint(MakeTimeFields(1000, 3000), TEXT("\"asInt\":\"-2\""))));
		TestLine(*this, TEXT("Counter with the same name is a separate series"),
			Serializer.ToOtlpJson(MakeIntRecord(EVerseTelemetryInstrument::Counter, 1, 3000)),
			MakeExpectedSumLine(1, true, MakeExpectedDataPoint(MakeTimeFields(1000, 3000), TEXT("\"asInt\":\"1\""))));
	}

	{
		FOtlpSessionSerializer Serializer;
		Serializer.BeginSession(SessionStart);

		auto MakeAttributedRecord = [](int64 TimeUnixNano, int64 A, int64 B, bool bReversed)
		{
			FVerseTelemetryRecord Record = MakeIntRecord(EVerseTelemetryInstrument::Counter, 1, TimeUnixNano);
			const FVerseTelemetryAttribute AttributeA{ TEXT("a"), FVerseTelemetryAttributeValue(TInPlaceType<int64>(), A) };
			const FVerseTelemetryAttribute AttributeB{ TEXT("b"), FVerseTelemetryAttributeValue(TInPlaceType<int64>(), B) };
			Record.Attributes = bReversed ? TArray<FVerseTelemetryAttribute>{ AttributeB, AttributeA } : TArray<FVerseTelemetryAttribute>{ AttributeA, AttributeB };
			return Record;
		};

		const FString AttributesAB = TEXT(",{\"key\":\"a\",\"value\":{\"intValue\":\"1\"}},{\"key\":\"b\",\"value\":{\"intValue\":\"2\"}}");
		const FString AttributesBA = TEXT(",{\"key\":\"b\",\"value\":{\"intValue\":\"2\"}},{\"key\":\"a\",\"value\":{\"intValue\":\"1\"}}");
		const FString AttributesAB3 = TEXT(",{\"key\":\"a\",\"value\":{\"intValue\":\"1\"}},{\"key\":\"b\",\"value\":{\"intValue\":\"3\"}}");

		Serializer.ToOtlpJson(MakeAttributedRecord(2000, 1, 2, false));
		TestLine(*this, TEXT("Attribute order doesn't change the series"),
			Serializer.ToOtlpJson(MakeAttributedRecord(3000, 1, 2, true)),
			MakeExpectedSumLine(1, true, MakeExpectedDataPoint(MakeTimeFields(2000, 3000), TEXT("\"asInt\":\"1\""), AttributesBA)));
		TestLine(*this, TEXT("Different attribute values are a separate series"),
			Serializer.ToOtlpJson(MakeAttributedRecord(4000, 1, 3, false)),
			MakeExpectedSumLine(1, true, MakeExpectedDataPoint(MakeTimeFields(1000, 4000), TEXT("\"asInt\":\"1\""), AttributesAB3)));
		TestLine(*this, TEXT("Original series continues"),
			Serializer.ToOtlpJson(MakeAttributedRecord(5000, 1, 2, false)),
			MakeExpectedSumLine(1, true, MakeExpectedDataPoint(MakeTimeFields(3000, 5000), TEXT("\"asInt\":\"1\""), AttributesAB)));
	}

	{
		FOtlpSessionSerializer Serializer;
		Serializer.BeginSession(SessionStart);

		const TCHAR* HistogramFields =
			TEXT("\"count\":\"1\",\"sum\":2.5,\"scale\":8,\"zeroCount\":\"0\",\"positive\":{\"offset\":338,\"bucketCounts\":[\"1\"]},")
			TEXT("\"min\":2.5,\"max\":2.5");

		TestLine(*this, TEXT("First histogram point starts at the session start"),
			Serializer.ToOtlpJson(MakeDoubleRecord(EVerseTelemetryInstrument::Histogram, 2.5, 2000)),
			MakeExpectedHistogramLine(MakeExpectedDataPoint(MakeTimeFields(1000, 2000), HistogramFields)));

		AddExpectedMessage(TEXT("isn't finite"), ELogVerbosity::Warning, EAutomationExpectedMessageFlags::Contains, -1, false);
		TestTrue(TEXT("Session drops a NaN histogram sample"),
			Serializer.ToOtlpJson(MakeDoubleRecord(EVerseTelemetryInstrument::Histogram, std::numeric_limits<double>::quiet_NaN(), 3000)).IsEmpty());

		TestLine(*this, TEXT("Dropped sample doesn't advance the series"),
			Serializer.ToOtlpJson(MakeDoubleRecord(EVerseTelemetryInstrument::Histogram, 2.5, 4000)),
			MakeExpectedHistogramLine(MakeExpectedDataPoint(MakeTimeFields(2000, 4000), HistogramFields)));

		TestLine(*this, TEXT("Gauge has no start time"),
			Serializer.ToOtlpJson(MakeDoubleRecord(EVerseTelemetryInstrument::Gauge, 2.5, 5000)),
			MakeExpectedMetricsLine(TEXT("gauge"), FString(), MakeExpectedDataPoint(MakeTimeFields(5000), TEXT("\"asDouble\":2.5"))));
	}

	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FVerseTelemetryOtlpJsonResourceAttributesTest,
	"System.Verse.Telemetry.OtlpJson.ResourceAttributes",
	EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::EngineFilter)

bool FVerseTelemetryOtlpJsonResourceAttributesTest::RunTest(const FString& Parameters)
{
	using namespace UE::VerseTelemetry::Tests;
	using UE::OpenTelemetry::FOtlpSessionSerializer;

	auto MakeResourceAttributes = [](const TCHAR* Value)
	{
		return MakeShared<const TArray<FVerseTelemetryAttribute>>(TArray<FVerseTelemetryAttribute>{
			{ TEXT("test.resource"), FVerseTelemetryAttributeValue(TInPlaceType<FString>(), Value) },
			{ TEXT("test.count"), FVerseTelemetryAttributeValue(TInPlaceType<int64>(), 7) } });
	};

	const FString ExpectedResource =
		TEXT("\"resource\":{\"attributes\":[{\"key\":\"service.name\",\"value\":{\"stringValue\":\"test_service\"}},")
		TEXT("{\"key\":\"test.resource\",\"value\":{\"stringValue\":\"r1\"}},{\"key\":\"test.count\",\"value\":{\"intValue\":\"7\"}}]}");

	FVerseTelemetryRecord Event = MakeTestRecord(EVerseTelemetryInstrument::Event);
	Event.ResourceAttributes = MakeResourceAttributes(TEXT("r1"));
	const FString EventLine(*UE::OpenTelemetry::ToOtlpJson(Event));
	TestTrue(TEXT("Event resource holds the attributes after service.name"), EventLine.Contains(ExpectedResource, ESearchCase::CaseSensitive));

	FOtlpSessionSerializer Serializer;
	Serializer.BeginSession(1000);

	FVerseTelemetryRecord First = MakeIntRecord(EVerseTelemetryInstrument::Counter, 1, 2000);
	First.ResourceAttributes = MakeResourceAttributes(TEXT("r1"));
	const FString FirstLine(*Serializer.ToOtlpJson(First));
	TestTrue(TEXT("Metric resource holds the attributes"), FirstLine.Contains(ExpectedResource, ESearchCase::CaseSensitive));

	FVerseTelemetryRecord SameResource = MakeIntRecord(EVerseTelemetryInstrument::Counter, 1, 3000);
	SameResource.ResourceAttributes = MakeResourceAttributes(TEXT("r1"));
	TestTrue(TEXT("Equal resource attributes continue the series"),
		FString(*Serializer.ToOtlpJson(SameResource)).Contains(MakeTimeFields(2000, 3000)));

	FVerseTelemetryRecord OtherResource = MakeIntRecord(EVerseTelemetryInstrument::Counter, 1, 4000);
	OtherResource.ResourceAttributes = MakeResourceAttributes(TEXT("r2"));
	TestTrue(TEXT("Different resource attributes are a separate series"),
		FString(*Serializer.ToOtlpJson(OtherResource)).Contains(MakeTimeFields(1000, 4000)));

	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FVerseTelemetryOtlpJsonMeasurementAttributesTest,
	"System.Verse.Telemetry.OtlpJson.MeasurementAttributes",
	EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::EngineFilter)

bool FVerseTelemetryOtlpJsonMeasurementAttributesTest::RunTest(const FString& Parameters)
{
	using namespace UE::VerseTelemetry::Tests;
	using UE::OpenTelemetry::FOtlpSessionSerializer;

	auto MakeIntAttribute = [](const TCHAR* Key, int64 Value)
	{
		return FVerseTelemetryAttribute{ Key, FVerseTelemetryAttributeValue(TInPlaceType<int64>(), Value) };
	};

	{
		FVerseTelemetryRecord Record = MakeIntRecord(EVerseTelemetryInstrument::Counter, 1);
		Record.Attributes = { MakeIntAttribute(TEXT("a"), 1), MakeIntAttribute(TEXT("b"), 2), MakeIntAttribute(TEXT("a"), 3) };
		TestOtlpJson(*this, TEXT("Repeated key keeps its first position and takes the last value"), Record,
			MakeExpectedSumLine(1, true, MakeExpectedDataPoint(MakeTimeFields(TestTimeUnixNano), TEXT("\"asInt\":\"1\""),
				TEXT(",{\"key\":\"a\",\"value\":{\"intValue\":\"3\"}},{\"key\":\"b\",\"value\":{\"intValue\":\"2\"}}"))));
	}

	{
		FVerseTelemetryRecord Record = MakeIntRecord(EVerseTelemetryInstrument::Counter, 1);
		Record.Attributes = {
			{ TEXT("telemetry_scope.kind"), FVerseTelemetryAttributeValue(TInPlaceType<FString>(), TEXT("team")) },
			{ TEXT("telemetry_scope.id"), FVerseTelemetryAttributeValue(TInPlaceType<FString>(), TEXT("t1")) },
			MakeIntAttribute(TEXT("a"), 1) };
		TestOtlpJson(*this, TEXT("Reserved keys are dropped"), Record,
			MakeExpectedSumLine(1, true, MakeExpectedDataPoint(MakeTimeFields(TestTimeUnixNano), TEXT("\"asInt\":\"1\""),
				TEXT(",{\"key\":\"a\",\"value\":{\"intValue\":\"1\"}}"))));
	}

	{
		FVerseTelemetryRecord Record = MakeTestRecord(EVerseTelemetryInstrument::Event);
		Record.LogRecordUid = FGuid(1, 2, 3, 4);
		Record.Attributes = { { TEXT("log.record.uid"), FVerseTelemetryAttributeValue(TInPlaceType<FString>(), TEXT("spoofed")) } };
		const FString Line(*UE::OpenTelemetry::ToOtlpJson(Record));
		TestFalse(TEXT("Event drops a caller's log.record.uid"), Line.Contains(TEXT("spoofed")));
		TestTrue(TEXT("Event keeps its own log.record.uid"), Line.Contains(TEXT("\"key\":\"log.record.uid\"")));
	}

	{
		FOtlpSessionSerializer Serializer;
		Serializer.BeginSession(1000);

		FVerseTelemetryRecord First = MakeIntRecord(EVerseTelemetryInstrument::Counter, 1, 2000);
		First.Attributes = { MakeIntAttribute(TEXT("a"), 2) };
		Serializer.ToOtlpJson(First);

		FVerseTelemetryRecord Repeated = MakeIntRecord(EVerseTelemetryInstrument::Counter, 1, 3000);
		Repeated.Attributes = { MakeIntAttribute(TEXT("a"), 1), MakeIntAttribute(TEXT("a"), 2) };
		TestTrue(TEXT("Series is keyed by the attributes written, not those given"),
			FString(*Serializer.ToOtlpJson(Repeated)).Contains(MakeTimeFields(2000, 3000)));
	}

	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FVerseTelemetryOtlpJsonCardinalityLimitTest,
	"System.Verse.Telemetry.OtlpJson.CardinalityLimit",
	EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::EngineFilter)

bool FVerseTelemetryOtlpJsonCardinalityLimitTest::RunTest(const FString& Parameters)
{
	using namespace UE::VerseTelemetry::Tests;
	using UE::OpenTelemetry::FOtlpSessionSerializer;

	// Once for each instrument that overflows: the counter, the up/down counter and the histogram
	AddExpectedMessage(TEXT("reached its limit"), ELogVerbosity::Warning, EAutomationExpectedMessageFlags::Contains, 3, false);

	const FString OverflowAttributes = TEXT("\"attributes\":[{\"key\":\"otel.metric.overflow\",\"value\":{\"boolValue\":true}}]");

	auto WithAttribute = [](FVerseTelemetryRecord Record, int64 Value)
	{
		Record.Attributes = { { TEXT("a"), FVerseTelemetryAttributeValue(TInPlaceType<int64>(), Value) } };
		return Record;
	};

	FOtlpSessionSerializer Serializer(2);
	Serializer.BeginSession(1000);

	auto ToLine = [&Serializer](const FVerseTelemetryRecord& Record)
	{
		return FString(*Serializer.ToOtlpJson(Record));
	};

	ToLine(WithAttribute(MakeIntRecord(EVerseTelemetryInstrument::Counter, 1, 2000), 1));
	ToLine(WithAttribute(MakeIntRecord(EVerseTelemetryInstrument::Counter, 1, 3000), 2));

	const FString FirstOverflow = ToLine(WithAttribute(MakeIntRecord(EVerseTelemetryInstrument::Counter, 1, 4000), 3));
	TestTrue(TEXT("Attribute set past the limit is in the overflow series"), FirstOverflow.Contains(OverflowAttributes));
	TestTrue(TEXT("Overflow series starts at the session start"), FirstOverflow.Contains(MakeTimeFields(1000, 4000)));

	const FString SecondOverflow = ToLine(WithAttribute(MakeIntRecord(EVerseTelemetryInstrument::Counter, 1, 5000), 4));
	TestTrue(TEXT("Another new attribute set continues the overflow series"),
		SecondOverflow.Contains(OverflowAttributes) && SecondOverflow.Contains(MakeTimeFields(4000, 5000)));

	const FString Existing = ToLine(WithAttribute(MakeIntRecord(EVerseTelemetryInstrument::Counter, 1, 6000), 1));
	TestTrue(TEXT("Series from before the limit carry on"),
		!Existing.Contains(OverflowAttributes) && Existing.Contains(MakeTimeFields(2000, 6000)));

	FVerseTelemetryRecord OtherScope = WithAttribute(MakeIntRecord(EVerseTelemetryInstrument::Counter, 1, 7000), 1);
	OtherScope.ScopeId = TEXT("p2");
	TestTrue(TEXT("The scope is part of the attribute set"), ToLine(OtherScope).Contains(OverflowAttributes));

	FVerseTelemetryRecord OtherInstrument = WithAttribute(MakeIntRecord(EVerseTelemetryInstrument::Counter, 1, 7000), 9);
	OtherInstrument.InstrumentName = TEXT("/creator@fortnite.com/MyIsland/other_channel");
	TestFalse(TEXT("Each instrument has its own limit"), ToLine(OtherInstrument).Contains(OverflowAttributes));

	ToLine(WithAttribute(MakeIntRecord(EVerseTelemetryInstrument::UpDownCounter, 1, 2000), 1));
	ToLine(WithAttribute(MakeIntRecord(EVerseTelemetryInstrument::UpDownCounter, 1, 3000), 2));
	ToLine(WithAttribute(MakeIntRecord(EVerseTelemetryInstrument::UpDownCounter, 5, 4000), 3));
	TestTrue(TEXT("Overflow series of an up/down counter totals the measurements past the limit"),
		ToLine(WithAttribute(MakeIntRecord(EVerseTelemetryInstrument::UpDownCounter, 7, 5000), 4)).Contains(TEXT("\"asInt\":\"12\"")));

	ToLine(WithAttribute(MakeDoubleRecord(EVerseTelemetryInstrument::Histogram, 1.0, 2000), 1));
	ToLine(WithAttribute(MakeDoubleRecord(EVerseTelemetryInstrument::Histogram, 1.0, 3000), 2));
	TestTrue(TEXT("Histograms have the limit"),
		ToLine(WithAttribute(MakeDoubleRecord(EVerseTelemetryInstrument::Histogram, 1.0, 4000), 3)).Contains(OverflowAttributes));

	TestFalse(TEXT("Gauges have no limit"),
		ToLine(WithAttribute(MakeDoubleRecord(EVerseTelemetryInstrument::Gauge, 1.0, 4000), 3)).Contains(OverflowAttributes));

	Serializer.BeginSession(10000);
	const FString NextSession = ToLine(WithAttribute(MakeIntRecord(EVerseTelemetryInstrument::Counter, 1, 11000), 3));
	TestTrue(TEXT("A new session resets the limit"),
		!NextSession.Contains(OverflowAttributes) && NextSession.Contains(MakeTimeFields(10000, 11000)));

	return true;
}

#endif // WITH_DEV_AUTOMATION_TESTS
