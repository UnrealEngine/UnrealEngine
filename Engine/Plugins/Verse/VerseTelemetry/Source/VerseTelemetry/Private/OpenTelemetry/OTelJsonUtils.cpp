// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "OpenTelemetry/OTelJsonUtils.h"
#include "Containers/Array.h"
#include "Containers/ContainerAllocationPolicies.h"
#include "Containers/StringConv.h"
#include "Dom/JsonObject.h"
#include "Dom/JsonValue.h"
#include "Engine/Engine.h"
#include "HAL/UnrealMemory.h"
#include "Hash/CityHash.h"
#include "Math/UnrealMathUtility.h"
#include "Misc/App.h"
#include "Misc/CoreMiscDefines.h"
#include "Misc/Guid.h"
#include "Misc/Optional.h"
#include "Policies/CondensedJsonPrintPolicy.h"
#include "Serialization/JsonSerializer.h"
#include "Serialization/JsonWriter.h"
#include "Settings/VerseTelemetrySettings.h"
#include "Subsystems/VerseTelemetrySubsystem.h"
#include "Templates/SharedPointer.h"
#include "VerseTelemetryLogging.h"
#include "VerseTelemetryRecord.h"

namespace UE::OpenTelemetry
{
	namespace Private
	{
		// Verse path of this module, identifying it as the instrumentation scope that produced the telemetry
		const TCHAR* const FallbackInstrumentationScopeName = TEXT("/UnrealEngine.com/Telemetry");

		const TCHAR* const ScopeKindAttributeKey = TEXT("telemetry_scope.kind");
		const TCHAR* const ScopeIdAttributeKey = TEXT("telemetry_scope.id");
		const TCHAR* const LogRecordUidAttributeKey = TEXT("log.record.uid");

		// The only attribute of an instrument's overflow series, see FOtlpSessionSerializer
		const TCHAR* const OverflowAttributeKey = TEXT("otel.metric.overflow");

		// OTLP AggregationTemporality. OTLP/JSON requires enums to be encoded as integers rather than names.
		constexpr int32 AggregationTemporalityDelta = 1;
		constexpr int32 AggregationTemporalityCumulative = 2;

		constexpr int32 MaxInstrumentNameLength = 255;

		// Each bucket's bounds are 2^(2^-Scale) times the one below, about 0.27% wider at scale 8.
		// 8 is the finest scale Prometheus native histograms accept, so backends built on them needn't downscale.
		constexpr int32 ExponentialHistogramScale = 8;

		// 2^Scale / ln(2), which turns a natural logarithm into a bucket index
		constexpr double ExponentialHistogramScaleFactor = (1 << ExponentialHistogramScale) * 1.4426950408889634;

		struct FPointTiming
		{
			int64 TimeUnixNano = 0;
			TOptional<int64> StartTimeUnixNano;
		};

		bool IsAsciiLetter(TCHAR Ch)
		{
			return (Ch >= TEXT('A') && Ch <= TEXT('Z')) || (Ch >= TEXT('a') && Ch <= TEXT('z'));
		}

		bool IsValidInstrumentNameChar(TCHAR Ch)
		{
			return IsAsciiLetter(Ch) || (Ch >= TEXT('0') && Ch <= TEXT('9'))
				|| Ch == TEXT('_') || Ch == TEXT('.') || Ch == TEXT('-') || Ch == TEXT('/');
		}

		// OTLP/JSON follows the proto3 JSON mapping, which writes NaN and infinities as strings because JSON numbers can't hold them
		void SetDoubleField(const TSharedRef<FJsonObject>& InObject, FStringView InField, double InValue)
		{
			if (FMath::IsFinite(InValue))
			{
				InObject->SetNumberField(InField, InValue);
			}
			else if (FMath::IsNaN(InValue))
			{
				InObject->SetStringField(InField, TEXT("NaN"));
			}
			else
			{
				InObject->SetStringField(InField, InValue > 0.0 ? TEXT("Infinity") : TEXT("-Infinity"));
			}
		}

		// The time fields in the OTel spec are strings rather than integers
		void SetUnixNanoField(const TSharedRef<FJsonObject>& InObject, FStringView InField, int64 InUnixNano)
		{
			InObject->SetStringField(InField, LexToString(InUnixNano));
		}

		TSharedPtr<FJsonValue> MakeAttribute(const FString& InKey, const FVerseTelemetryAttributeValue& InValue)
		{
			TSharedRef<FJsonObject> ValueObject = MakeShared<FJsonObject>();
			if (const int64* IntValue = InValue.TryGet<int64>())
			{
				// OTLP/JSON encodes 64-bit integers as strings, as a JSON number (a double) can't hold every int64 exactly
				ValueObject->SetStringField(TEXT("intValue"), LexToString(*IntValue));
			}
			else if (const double* DoubleValue = InValue.TryGet<double>())
			{
				SetDoubleField(ValueObject, TEXT("doubleValue"), *DoubleValue);
			}
			else
			{
				ValueObject->SetStringField(TEXT("stringValue"), InValue.Get<FString>());
			}

			TSharedRef<FJsonObject> AttributeObject = MakeShared<FJsonObject>();
			AttributeObject->SetStringField(TEXT("key"), InKey);
			AttributeObject->SetObjectField(TEXT("value"), ValueObject);

			return MakeShared<FJsonValueObject>(AttributeObject);
		}

		TArray<TSharedPtr<FJsonValue>> MakeSingleObjectArray(const TSharedRef<FJsonObject>& InObject)
		{
			return { MakeShared<FJsonValueObject>(InObject) };
		}

		using FAttributeList = TArray<const FVerseTelemetryAttribute*, TInlineAllocator<8>>;

		/**
		 * The caller-supplied attributes a record is written with. OTLP requires the keys on a data point or log record to be unique, so a
		 * key the serializer writes itself is dropped, and a repeated key keeps its first position but takes the last value given, as
		 * setting an OTel attribute again does.
		 */
		FAttributeList GetCallerAttributes(const FVerseTelemetryRecord& InRecord)
		{
			FAttributeList Result;
			Result.Reserve(InRecord.Attributes.Num());
			for (const FVerseTelemetryAttribute& Attribute : InRecord.Attributes)
			{
				// Warned about in MakeRecord, once per measurement, as a record is serialized more than once
				if (IsReservedAttributeKey(Attribute.Key))
				{
					continue;
				}

				if (const FVerseTelemetryAttribute** Existing = Result.FindByPredicate([&Attribute](const FVerseTelemetryAttribute* Other)
				{
					return Other->Key.Equals(Attribute.Key, ESearchCase::CaseSensitive);
				}))
				{
					*Existing = &Attribute;
				}
				else
				{
					Result.Add(&Attribute);
				}
			}

			return Result;
		}

		// Builds the OTLP attributes for a single measurement: the scope's kind and id, followed by any caller-supplied attributes.
		TArray<TSharedPtr<FJsonValue>> MakeMeasurementAttributes(const FVerseTelemetryRecord& InRecord)
		{
			const FAttributeList CallerAttributes = GetCallerAttributes(InRecord);

			TArray<TSharedPtr<FJsonValue>> Result;
			Result.Reserve(CallerAttributes.Num() + 2);
			Result.Add(MakeAttribute(ScopeKindAttributeKey, FVerseTelemetryAttributeValue(TInPlaceType<FString>(), InRecord.ScopeKind)));
			Result.Add(MakeAttribute(ScopeIdAttributeKey, FVerseTelemetryAttributeValue(TInPlaceType<FString>(), InRecord.ScopeId)));

			for (const FVerseTelemetryAttribute* Attribute : CallerAttributes)
			{
				Result.Add(MakeAttribute(Attribute->Key, Attribute->Value));
			}

			return Result;
		}

		// The attributes of an overflow series. A bool attribute, which FVerseTelemetryAttributeValue has no type for.
		TArray<TSharedPtr<FJsonValue>> MakeOverflowAttributes()
		{
			TSharedRef<FJsonObject> ValueObject = MakeShared<FJsonObject>();
			ValueObject->SetBoolField(TEXT("boolValue"), true);

			TSharedRef<FJsonObject> AttributeObject = MakeShared<FJsonObject>();
			AttributeObject->SetStringField(TEXT("key"), OverflowAttributeKey);
			AttributeObject->SetObjectField(TEXT("value"), ValueObject);

			return MakeSingleObjectArray(AttributeObject);
		}

		/**
		 * Creates a metric data point carrying the measurement attributes and times. The caller adds the value fields.
		 * @param bInIsOverflow	Whether the point is in its instrument's overflow series, so it has the overflow attribute instead
		 */
		TSharedRef<FJsonObject> MakeDataPoint(const FVerseTelemetryRecord& InRecord, const FPointTiming& InTiming, bool bInIsOverflow = false)
		{
			TSharedRef<FJsonObject> DataPoint = MakeShared<FJsonObject>();
			DataPoint->SetArrayField(TEXT("attributes"), bInIsOverflow ? MakeOverflowAttributes() : MakeMeasurementAttributes(InRecord));
			if (InTiming.StartTimeUnixNano.IsSet())
			{
				SetUnixNanoField(DataPoint, TEXT("startTimeUnixNano"), InTiming.StartTimeUnixNano.GetValue());
			}
			SetUnixNanoField(DataPoint, TEXT("timeUnixNano"), InTiming.TimeUnixNano);
			return DataPoint;
		}

		// Builds the resource -> instrumentation scope -> records nesting shared by all OTLP export requests
		TSharedRef<FJsonObject> MakeExportRequest(
			const FVerseTelemetryRecord& InRecord,
			FStringView InResourceField,
			FStringView InScopeField,
			FStringView InRecordsField,
			const TSharedRef<FJsonObject>& InPayload)
		{
			TSharedRef<FJsonObject> InstrumentationScope = MakeShared<FJsonObject>();
			InstrumentationScope->SetStringField(TEXT("name"), InRecord.InstrumentationScopeName);

			TSharedRef<FJsonObject> ScopeEntry = MakeShared<FJsonObject>();
			ScopeEntry->SetObjectField(TEXT("scope"), InstrumentationScope);
			ScopeEntry->SetArrayField(InRecordsField, MakeSingleObjectArray(InPayload));

			TArray<TSharedPtr<FJsonValue>> ResourceAttributes;
			ResourceAttributes.Add(MakeAttribute(ServiceNameAttributeKey, FVerseTelemetryAttributeValue(TInPlaceType<FString>(), InRecord.ServiceName)));
			if (InRecord.ResourceAttributes)
			{
				for (const FVerseTelemetryAttribute& Attribute : *InRecord.ResourceAttributes)
				{
					ResourceAttributes.Add(MakeAttribute(Attribute.Key, Attribute.Value));
				}
			}

			TSharedRef<FJsonObject> Resource = MakeShared<FJsonObject>();
			Resource->SetArrayField(TEXT("attributes"), MoveTemp(ResourceAttributes));

			TSharedRef<FJsonObject> ResourceEntry = MakeShared<FJsonObject>();
			ResourceEntry->SetObjectField(TEXT("resource"), Resource);
			ResourceEntry->SetArrayField(InScopeField, MakeSingleObjectArray(ScopeEntry));

			TSharedRef<FJsonObject> Request = MakeShared<FJsonObject>();
			Request->SetArrayField(InResourceField, MakeSingleObjectArray(ResourceEntry));
			return Request;
		}

		/**
		 * Wraps a metric with a single data point in an ExportMetricsServiceRequest.
		 * @param InMetricDataField	Field name of the metric's data, which also determines its type. eg "sum", "gauge" or "exponentialHistogram"
		 * @param InMetricData		Type-specific fields of the metric data, such as aggregationTemporality. The data point is added to this object.
		 * @param InDataPoint		The measurement, see MakeDataPoint
		 */
		TSharedRef<FJsonObject> MakeMetricsRequest(
			const FVerseTelemetryRecord& InRecord,
			FStringView InMetricDataField,
			const TSharedRef<FJsonObject>& InMetricData,
			const TSharedRef<FJsonObject>& InDataPoint)
		{
			InMetricData->SetArrayField(TEXT("dataPoints"), MakeSingleObjectArray(InDataPoint));

			TSharedRef<FJsonObject> Metric = MakeShared<FJsonObject>();
			Metric->SetStringField(TEXT("name"), MakeInstrumentName(InRecord.InstrumentName));
			Metric->SetObjectField(InMetricDataField, InMetricData);

			return MakeExportRequest(InRecord, TEXT("resourceMetrics"), TEXT("scopeMetrics"), TEXT("metrics"), Metric);
		}

		TSharedRef<FJsonObject> MakeSumRequest(
			const FVerseTelemetryRecord& InRecord,
			const FPointTiming& InTiming,
			int64 InValue,
			int32 InAggregationTemporality,
			bool bInIsOverflow = false)
		{
			TSharedRef<FJsonObject> DataPoint = MakeDataPoint(InRecord, InTiming, bInIsOverflow);
			DataPoint->SetStringField(TEXT("asInt"), LexToString(InValue));

			TSharedRef<FJsonObject> Sum = MakeShared<FJsonObject>();
			Sum->SetNumberField(TEXT("aggregationTemporality"), InAggregationTemporality);
			Sum->SetBoolField(TEXT("isMonotonic"), InRecord.Instrument == EVerseTelemetryInstrument::Counter);

			return MakeMetricsRequest(InRecord, TEXT("sum"), Sum, DataPoint);
		}

		TSharedRef<FJsonObject> MakeGaugeRequest(const FVerseTelemetryRecord& InRecord)
		{
			TSharedRef<FJsonObject> DataPoint = MakeDataPoint(InRecord, FPointTiming{ InRecord.TimeUnixNano });
			SetDoubleField(DataPoint, TEXT("asDouble"), InRecord.Value.Get<double>());

			return MakeMetricsRequest(InRecord, TEXT("gauge"), MakeShared<FJsonObject>(), DataPoint);
		}

		/**
		 * Index of the exponential histogram bucket holding a positive, finite value, using the OTel data model's logarithm mapping.
		 * Buckets are upper-inclusive, so an exact power of two is computed exactly rather than risk landing one bucket too high.
		 */
		int32 GetExponentialBucketIndex(double InMagnitude)
		{
			// Powers of two are found from the bits rather than std::frexp, which AutoRTFM has no transactional mapping for, so calling it
			// from a Verse transaction is fatal
			constexpr int32 FractionBits = 52;
			constexpr int32 ExponentBias = 1023;
			constexpr int32 SubnormalExponentOffset = ExponentBias + FractionBits - 1;

			uint64 Bits = 0;
			FMemory::Memcpy(&Bits, &InMagnitude, sizeof(Bits));
			const uint64 Fraction = Bits & ((uint64(1) << FractionBits) - 1);
			const int32 BiasedExponent = static_cast<int32>((Bits >> FractionBits) & 0x7FF);

			if (BiasedExponent != 0 && Fraction == 0)
			{
				return (BiasedExponent - ExponentBias) * (1 << ExponentialHistogramScale) - 1;
			}
			if (BiasedExponent == 0 && FMath::IsPowerOfTwo(Fraction))
			{
				const int32 Log2 = static_cast<int32>(FMath::FloorLog2_64(Fraction)) - SubnormalExponentOffset;
				return Log2 * (1 << ExponentialHistogramScale) - 1;
			}

			return FMath::FloorToInt32(FMath::Loge(InMagnitude) * ExponentialHistogramScaleFactor);
		}

		// Each call reports one sample, as a single-sample exponential histogram. Unlike fixed buckets, that needs no assumption about
		// the unit or range of values, and merges into an accurate distribution downstream.
		TSharedPtr<FJsonObject> MakeHistogramRequest(const FVerseTelemetryRecord& InRecord, const FPointTiming& InTiming, bool bInIsOverflow = false)
		{
			const double Value = InRecord.Value.Get<double>();

			// Exponential histograms have no bucket for NaN or infinities, and OTLP requires the count to match the buckets
			if (!FMath::IsFinite(Value))
			{
				UE_CALL_ONCE([&InRecord]()
				{
					UE_LOGF(LogVerseTelemetry, Warning,
						"Histogram %ls recorded a sample that isn't finite, which OTLP can't represent, so it was dropped. "
						"Later samples like this are dropped without a warning.", *InRecord.InstrumentName);
				});
				return nullptr;
			}

			TSharedRef<FJsonObject> DataPoint = MakeDataPoint(InRecord, InTiming, bInIsOverflow);
			DataPoint->SetStringField(TEXT("count"), TEXT("1"));

			// The OTLP data model requires sum to be omitted when negative samples are recorded
			if (Value >= 0.0)
			{
				DataPoint->SetNumberField(TEXT("sum"), Value);
			}

			DataPoint->SetNumberField(TEXT("scale"), ExponentialHistogramScale);
			DataPoint->SetStringField(TEXT("zeroCount"), Value == 0.0 ? TEXT("1") : TEXT("0"));

			if (Value != 0.0)
			{
				TArray<TSharedPtr<FJsonValue>> BucketCounts;
				BucketCounts.Add(MakeShared<FJsonValueString>(TEXT("1")));

				TSharedRef<FJsonObject> Buckets = MakeShared<FJsonObject>();
				Buckets->SetNumberField(TEXT("offset"), GetExponentialBucketIndex(FMath::Abs(Value)));
				Buckets->SetArrayField(TEXT("bucketCounts"), MoveTemp(BucketCounts));
				DataPoint->SetObjectField(Value > 0.0 ? TEXT("positive") : TEXT("negative"), Buckets);
			}

			DataPoint->SetNumberField(TEXT("min"), Value);
			DataPoint->SetNumberField(TEXT("max"), Value);

			TSharedRef<FJsonObject> Histogram = MakeShared<FJsonObject>();
			Histogram->SetNumberField(TEXT("aggregationTemporality"), AggregationTemporalityDelta);

			return MakeMetricsRequest(InRecord, TEXT("exponentialHistogram"), Histogram, DataPoint);
		}

		// OpenTelemetry represents events as log records identified by an event name
		TSharedRef<FJsonObject> MakeEventRequest(const FVerseTelemetryRecord& InRecord)
		{
			TSharedRef<FJsonObject> LogRecord = MakeShared<FJsonObject>();
			SetUnixNanoField(LogRecord, TEXT("timeUnixNano"), InRecord.TimeUnixNano);

			// Unset fields are left out, as proto3 JSON allows, rather than written as SEVERITY_NUMBER_UNSPECIFIED and ""
			if (InRecord.SeverityNumber != 0)
			{
				LogRecord->SetNumberField(TEXT("severityNumber"), InRecord.SeverityNumber);
			}
			if (!InRecord.SeverityText.IsEmpty())
			{
				LogRecord->SetStringField(TEXT("severityText"), InRecord.SeverityText);
			}

			// eventName has no syntax rules, but sharing the instrument name mapping lets events and metrics be matched up
			LogRecord->SetStringField(TEXT("eventName"), MakeInstrumentName(InRecord.InstrumentName));

			TArray<TSharedPtr<FJsonValue>> Attributes = MakeMeasurementAttributes(InRecord);
			if (InRecord.LogRecordUid.IsValid())
			{
				const FString Uid = InRecord.LogRecordUid.ToString(EGuidFormats::DigitsWithHyphensLower);
				Attributes.Add(MakeAttribute(LogRecordUidAttributeKey, FVerseTelemetryAttributeValue(TInPlaceType<FString>(), Uid)));
			}
			LogRecord->SetArrayField(TEXT("attributes"), MoveTemp(Attributes));

			return MakeExportRequest(InRecord, TEXT("resourceLogs"), TEXT("scopeLogs"), TEXT("logRecords"), LogRecord);
		}

		TSharedPtr<FJsonObject> MakeStatelessRequest(const FVerseTelemetryRecord& InRecord)
		{
			const FPointTiming Timing{ InRecord.TimeUnixNano };

			switch (InRecord.Instrument)
			{
			case EVerseTelemetryInstrument::Counter:
			case EVerseTelemetryInstrument::UpDownCounter:
				return MakeSumRequest(InRecord, Timing, InRecord.Value.Get<int64>(), AggregationTemporalityDelta);

			case EVerseTelemetryInstrument::Gauge:
				return MakeGaugeRequest(InRecord);

			case EVerseTelemetryInstrument::Histogram:
				return MakeHistogramRequest(InRecord, Timing);

			case EVerseTelemetryInstrument::Event:
			default:
				return MakeEventRequest(InRecord);
			}
		}

		FUtf8String SerializeRequest(const TSharedPtr<FJsonObject>& InRequest)
		{
			FUtf8String JsonString;
			if (InRequest)
			{
				TSharedRef<TJsonWriter<UTF8CHAR, TCondensedJsonPrintPolicy<UTF8CHAR>>> Writer =
					TJsonWriterFactory<UTF8CHAR, TCondensedJsonPrintPolicy<UTF8CHAR>>::Create(&JsonString);
				FJsonSerializer::Serialize(InRequest.ToSharedRef(), Writer);
			}

			return JsonString;
		}

		// Length-prefixed, so that no combination of parts can produce the same key as another
		void AppendSeriesKeyPart(FString& OutKey, FStringView InPart)
		{
			OutKey.Appendf(TEXT("%d:"), InPart.Len());
			OutKey.Append(InPart);
		}

		/**
		 * Appends a set of attributes to a series key, with a count so that adjacent sets can't run together.
		 * Attributes are sorted, as OTel treats them as a set, so the same attributes given in a different order are the same series.
		 */
		void AppendSeriesKeyAttributes(FString& OutKey, FAttributeList&& InAttributes)
		{
			InAttributes.StableSort([](const FVerseTelemetryAttribute& A, const FVerseTelemetryAttribute& B)
			{
				return A.Key.Compare(B.Key, ESearchCase::CaseSensitive) < 0;
			});

			OutKey.Appendf(TEXT("%d;"), InAttributes.Num());
			for (const FVerseTelemetryAttribute* Attribute : InAttributes)
			{
				AppendSeriesKeyPart(OutKey, Attribute->Key);

				// Tagged with the type, as an int and a string attribute with the same text are different series
				if (const int64* IntValue = Attribute->Value.TryGet<int64>())
				{
					AppendSeriesKeyPart(OutKey, TEXT("i") + LexToString(*IntValue));
				}
				else if (const double* DoubleValue = Attribute->Value.TryGet<double>())
				{
					AppendSeriesKeyPart(OutKey, FString::Printf(TEXT("d%.17g"), *DoubleValue));
				}
				else
				{
					AppendSeriesKeyPart(OutKey, TEXT("s") + Attribute->Value.Get<FString>());
				}
			}
		}

		// The start of a record's series key, identifying its instrument: the instrument, its resource and its instrumentation scope
		FString MakeInstrumentKey(const FVerseTelemetryRecord& InRecord)
		{
			FString Key;
			Key.AppendInt(static_cast<int32>(InRecord.Instrument));
			AppendSeriesKeyPart(Key, InRecord.InstrumentName);
			AppendSeriesKeyPart(Key, InRecord.InstrumentationScopeName);
			AppendSeriesKeyPart(Key, InRecord.ServiceName);
			FAttributeList ResourceAttributes;
			if (InRecord.ResourceAttributes)
			{
				for (const FVerseTelemetryAttribute& Attribute : *InRecord.ResourceAttributes)
				{
					ResourceAttributes.Add(&Attribute);
				}
			}
			AppendSeriesKeyAttributes(Key, MoveTemp(ResourceAttributes));
			return Key;
		}

		// Appends the full set of attributes on a record's data points to its instrument key, making the key of its series
		void AppendSeriesKeyMeasurementAttributes(FString& OutKey, const FVerseTelemetryRecord& InRecord)
		{
			AppendSeriesKeyPart(OutKey, InRecord.ScopeKind);
			AppendSeriesKeyPart(OutKey, InRecord.ScopeId);
			AppendSeriesKeyAttributes(OutKey, GetCallerAttributes(InRecord));
		}
	}

	FUtf8String ToOtlpJson(const FVerseTelemetryRecord& Record)
	{
		return Private::SerializeRequest(Private::MakeStatelessRequest(Record));
	}

	bool IsReservedAttributeKey(FStringView Key)
	{
		using namespace Private;

		return Key.Equals(ScopeKindAttributeKey, ESearchCase::CaseSensitive)
			|| Key.Equals(ScopeIdAttributeKey, ESearchCase::CaseSensitive)
			|| Key.Equals(LogRecordUidAttributeKey, ESearchCase::CaseSensitive);
	}

	FString MakeInstrumentName(FStringView VersePath)
	{
		using namespace Private;

		FStringView Path = VersePath;
		if (Path.StartsWith(TEXT('/')))
		{
			Path.RightChopInline(1);
		}

		FString Name;
		Name.Reserve(Path.Len() + 4);
		for (TCHAR Ch : Path)
		{
			if (Ch == TEXT('@'))
			{
				Name.Append(TEXT("_at_"));
			}
			else
			{
				Name.AppendChar(IsValidInstrumentNameChar(Ch) ? Ch : TEXT('_'));
			}
		}

		// '@' can only appear in the domain, so a "_at_" already in the domain, or an added 'v', would let two Verse paths map to
		// the same name (eg "/a@b.com/X" and "/a_at_b.com/X", or "/1x.com/X" and "/v1x.com/X"). Those names, like truncated ones,
		// end with a hash of the full path to keep them unique.
		int32 DomainEnd = INDEX_NONE;
		if (!Path.FindChar(TEXT('/'), DomainEnd))
		{
			DomainEnd = Path.Len();
		}
		bool bNeedsPathHash = Path.Left(DomainEnd).Contains(TEXT("_at_"));

		if (Name.IsEmpty() || !IsAsciiLetter(Name[0]))
		{
			Name.InsertAt(0, TEXT('v'));
			bNeedsPathHash = true;
		}

		if (bNeedsPathHash || Name.Len() > MaxInstrumentNameLength)
		{
			const auto Utf8Path = StringCast<UTF8CHAR>(VersePath.GetData(), VersePath.Len());
			const uint32 PathHash = static_cast<uint32>(CityHash64(reinterpret_cast<const char*>(Utf8Path.Get()), Utf8Path.Length()));

			constexpr int32 HashSuffixLength = 9;
			Name.LeftInline(MaxInstrumentNameLength - HashSuffixLength);
			Name.Appendf(TEXT("_%08x"), PathHash);
		}

		return Name;
	}

	void FOtlpSessionSerializer::BeginSession(int64 InSessionStartUnixNano)
	{
		SessionStartUnixNano = InSessionStartUnixNano;
		SeriesStates.Reset();
		InstrumentSeriesCounts.Reset();
	}

	FUtf8String FOtlpSessionSerializer::ToOtlpJson(const FVerseTelemetryRecord& Record)
	{
		using namespace Private;

		switch (Record.Instrument)
		{
		case EVerseTelemetryInstrument::Counter:
		case EVerseTelemetryInstrument::UpDownCounter:
			break;

		case EVerseTelemetryInstrument::Histogram:
			// A sample that can't be written mustn't advance its series
			if (!FMath::IsFinite(Record.Value.Get<double>()))
			{
				return UE::OpenTelemetry::ToOtlpJson(Record);
			}
			break;

		default:
			return UE::OpenTelemetry::ToOtlpJson(Record);
		}

		const bool bIsCumulative = Record.Instrument == EVerseTelemetryInstrument::UpDownCounter;

		FString SeriesKey = MakeInstrumentKey(Record);
		const int32 InstrumentKeyLength = SeriesKey.Len();
		AppendSeriesKeyMeasurementAttributes(SeriesKey, Record);

		FSeriesState* State = SeriesStates.Find(SeriesKey);
		bool bIsOverflow = false;
		if (State == nullptr)
		{
			int32& SeriesCount = InstrumentSeriesCounts.FindOrAdd(SeriesKey.Left(InstrumentKeyLength));
			if (SeriesCount < MaxSeriesPerInstrument)
			{
				++SeriesCount;
			}
			else
			{
				bIsOverflow = true;

				// No series key has a '!' after the instrument key, where the length of the scope kind starts
				SeriesKey.LeftInline(InstrumentKeyLength);
				SeriesKey.AppendChar(TEXT('!'));
				State = SeriesStates.Find(SeriesKey);
				if (State == nullptr)
				{
					UE_LOGF(LogVerseTelemetry, Warning,
						"%ls reached its limit of %d attribute sets this session, so its measurements with new attribute sets are added "
						"together in a series with only the attribute %ls. Avoid attributes with unbounded values, such as unique IDs.",
						*Record.InstrumentName, MaxSeriesPerInstrument, OverflowAttributeKey);
				}
			}
		}

		const bool bIsNewSeries = State == nullptr;
		if (bIsNewSeries)
		{
			State = &SeriesStates.Add(MoveTemp(SeriesKey));

			// Clamped so a point never starts after its own time, eg if the clock is set back during the session
			State->StartTimeUnixNano = FMath::Min(SessionStartUnixNano, Record.TimeUnixNano);
			State->LastTimeUnixNano = State->StartTimeUnixNano;
		}

		FPointTiming Timing;
		Timing.TimeUnixNano = bIsNewSeries ? Record.TimeUnixNano : FMath::Max(Record.TimeUnixNano, State->LastTimeUnixNano + 1);
		Timing.StartTimeUnixNano = bIsCumulative ? State->StartTimeUnixNano : State->LastTimeUnixNano;
		State->LastTimeUnixNano = Timing.TimeUnixNano;

		TSharedPtr<FJsonObject> Request;
		if (Record.Instrument == EVerseTelemetryInstrument::Histogram)
		{
			Request = MakeHistogramRequest(Record, Timing, bIsOverflow);
		}
		else if (bIsCumulative)
		{
			State->Total += Record.Value.Get<int64>();
			Request = MakeSumRequest(Record, Timing, State->Total, AggregationTemporalityCumulative, bIsOverflow);
		}
		else
		{
			Request = MakeSumRequest(Record, Timing, Record.Value.Get<int64>(), AggregationTemporalityDelta, bIsOverflow);
		}

		return SerializeRequest(Request);
	}

	FString ResolveServiceName()
	{
		// runtime override
		if (GEngine)
		{
			if (UVerseTelemetrySubsystem* TelemetrySubsystem = GEngine->GetEngineSubsystem<UVerseTelemetrySubsystem>())
			{
				FString OverrideServiceName = TelemetrySubsystem->GetOverrideServiceName();
				if (!OverrideServiceName.IsEmpty())
				{
					return OverrideServiceName;
				}
			}
		}

		// project configured service name
		const UVerseTelemetrySettings* VerseTelemetrySettings = GetDefault<UVerseTelemetrySettings>();
		if (IsValid(VerseTelemetrySettings) && !VerseTelemetrySettings->DefaultServiceName.IsEmpty())
		{
			return VerseTelemetrySettings->DefaultServiceName;
		}

		// if neither are set, fall back to project name
		return FApp::GetProjectName();
	}

	FString ResolveInstrumentationScopeName()
	{
		// runtime override
		if (GEngine)
		{
			if (UVerseTelemetrySubsystem* TelemetrySubsystem = GEngine->GetEngineSubsystem<UVerseTelemetrySubsystem>())
			{
				FString OverrideScopeName = TelemetrySubsystem->GetOverrideScopeName();
				if (!OverrideScopeName.IsEmpty())
				{
					return OverrideScopeName;
				}
			}
		}

		// project configured default
		const UVerseTelemetrySettings* VerseTelemetrySettings = GetDefault<UVerseTelemetrySettings>();
		if (IsValid(VerseTelemetrySettings) && !VerseTelemetrySettings->DefaultScopeName.IsEmpty())
		{
			return VerseTelemetrySettings->DefaultScopeName;
		}

		// "/UnrealEngine.com/Telemetry" fallback
		return Private::FallbackInstrumentationScopeName;
	}
}
