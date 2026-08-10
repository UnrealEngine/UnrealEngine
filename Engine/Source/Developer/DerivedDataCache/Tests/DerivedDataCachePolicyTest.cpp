// Copyright Epic Games, Inc. All Rights Reserved.

#if WITH_LOW_LEVEL_TESTS

#include "DerivedDataCachePolicy.h"

#include "Containers/ArrayView.h"
#include "Containers/StringView.h"
#include "CoreTypes.h"
#include "DerivedDataCacheKey.h"
#include "DerivedDataCacheRecord.h"
#include "DerivedDataValue.h"
#include "DerivedDataValueId.h"
#include "IO/IoHash.h"
#include "Memory/MemoryView.h"
#include "Memory/SharedBuffer.h"
#include "Misc/StringBuilder.h"
#include "Serialization/CompactBinary.h"
#include "Serialization/CompactBinaryWriter.h"
#include "Templates/UnrealTemplate.h"
#include "TestHarness.h"

namespace UE::DerivedData
{

ECachePolicy ParseCachePolicy(FAnsiStringView Text);
ECachePolicy ParseCachePolicy(FWideStringView Text);
ECachePolicy ParseCachePolicy(FUtf8StringView Text);

struct FCachePolicyTextCase
{
	ECachePolicy Policy;
	const ANSICHAR* Text;
};

static constexpr FCachePolicyTextCase GCachePolicyTextCases[]
{
	{ ECachePolicy::None,                                     "None" },
	{ ECachePolicy::Default,                                  "Default" },
	{ ECachePolicy::Query,                                    "Query" },
	{ ECachePolicy::Store,                                    "Store" },
	{ ECachePolicy::Local,                                    "Local" },
	{ ECachePolicy::Remote,                                   "Remote" },
	{ ECachePolicy::QueryLocal,                               "QueryLocal" },
	{ ECachePolicy::QueryRemote,                              "QueryRemote" },
	{ ECachePolicy::StoreLocal,                               "StoreLocal" },
	{ ECachePolicy::StoreRemote,                              "StoreRemote" },
	{ ECachePolicy::Query | ECachePolicy::StoreLocal,         "Local,QueryRemote" },
	{ ECachePolicy::SkipData,                                 "SkipData" },
	{ ECachePolicy::SkipMeta,                                 "SkipMeta" },
	{ ECachePolicy::Default | ECachePolicy::SkipData,         "Default,SkipData" },
	{ ECachePolicy::Local | ECachePolicy::SkipMeta,           "Local,SkipMeta" },
	{ ECachePolicy::Default | ECachePolicy::PartialRecord,    "Default,PartialRecord" },
	{ ECachePolicy::Default | ECachePolicy::KeepAlive,        "Default,KeepAlive" },
	{ ECachePolicy::Default | ECachePolicy::NonDeterministic, "Default,NonDeterministic" },
	{ ECachePolicy::Default | ECachePolicy::SkipMeta | ECachePolicy::SkipData | ECachePolicy::PartialRecord |
		ECachePolicy::KeepAlive | ECachePolicy::NonDeterministic,
		"Default,SkipMeta,SkipData,PartialRecord,KeepAlive,NonDeterministic" },
};

[[nodiscard]] static FValue CreateCachePolicyTestValue(uint32 Value)
{
	return FValue::Compress(FSharedBuffer::MakeView(MakeMemoryView<uint32>({Value})));
}

[[nodiscard]] static FCbObject CreateCachePolicyTestMeta()
{
	TCbWriter<64> Writer;
	Writer.BeginObject();
	Writer.AddInteger(UTF8TEXTVIEW("Meta"), 42);
	Writer.EndObject();
	return Writer.Save().AsObject();
}

TEST_CASE("DerivedData::CachePolicy::Combine", "[DerivedData]")
{
	SECTION("PositiveFlagsAreUnioned")
	{
		CHECK(CombineCachePolicy(ECachePolicy::None, ECachePolicy::None) == ECachePolicy::None);
		CHECK(CombineCachePolicy(ECachePolicy::None, ECachePolicy::Default) == ECachePolicy::Default);
		CHECK(CombineCachePolicy(ECachePolicy::Local, ECachePolicy::Remote) == ECachePolicy::Default);
		CHECK(CombineCachePolicy(ECachePolicy::Query, ECachePolicy::StoreRemote) ==
			(ECachePolicy::Query | ECachePolicy::StoreRemote));
		CHECK(CombineCachePolicy(ECachePolicy::Default, ECachePolicy::Default | ECachePolicy::PartialRecord) ==
			(ECachePolicy::Default | ECachePolicy::PartialRecord));
		CHECK(CombineCachePolicy(ECachePolicy::Default | ECachePolicy::KeepAlive, ECachePolicy::Local) ==
			(ECachePolicy::Default | ECachePolicy::KeepAlive));
	}

	SECTION("NegativeFlagsAreIntersected")
	{
		CHECK(CombineCachePolicy(ECachePolicy::Local, ECachePolicy::Remote | ECachePolicy::SkipData) == ECachePolicy::Default);
		CHECK(CombineCachePolicy(ECachePolicy::Default, ECachePolicy::Local | ECachePolicy::SkipMeta) == ECachePolicy::Default);
		CHECK(CombineCachePolicy(ECachePolicy::Default, ECachePolicy::Default | ECachePolicy::NonDeterministic) == ECachePolicy::Default);
		CHECK(CombineCachePolicy(ECachePolicy::Default | ECachePolicy::SkipData, ECachePolicy::Default | ECachePolicy::SkipData)
			== (ECachePolicy::Default | ECachePolicy::SkipData));
		CHECK(CombineCachePolicy(ECachePolicy::Default | ECachePolicy::SkipMeta, ECachePolicy::Default | ECachePolicy::SkipMeta)
			== (ECachePolicy::Default | ECachePolicy::SkipMeta));
		CHECK(CombineCachePolicy(ECachePolicy::Default | ECachePolicy::NonDeterministic, ECachePolicy::Default | ECachePolicy::NonDeterministic)
			== (ECachePolicy::Default | ECachePolicy::NonDeterministic));
		CHECK(CombineCachePolicy(
			ECachePolicy::Default | ECachePolicy::SkipData | ECachePolicy::SkipMeta | ECachePolicy::NonDeterministic,
			ECachePolicy::Default | ECachePolicy::SkipMeta)
			== (ECachePolicy::Default | ECachePolicy::SkipMeta));
	}

	SECTION("IsCommutative")
	{
		for (const FCachePolicyTextCase& CaseA : GCachePolicyTextCases)
		{
			for (const FCachePolicyTextCase& CaseB : GCachePolicyTextCases)
			{
				CAPTURE(CaseA.Text, CaseB.Text);
				CHECK(CombineCachePolicy(CaseA.Policy, CaseB.Policy) ==
					CombineCachePolicy(CaseB.Policy, CaseA.Policy));
			}
		}
	}
}

TEST_CASE("DerivedData::CachePolicy::ToString", "[DerivedData]")
{
	SECTION("WritesEveryFlag")
	{
		for (const FCachePolicyTextCase& Case : GCachePolicyTextCases)
		{
			CAPTURE(Case.Text);
			CHECK(WriteToAnsiString<128>(Case.Policy).ToView() == Case.Text);
		}
	}

	SECTION("MasksUnknownFlags")
	{
		constexpr ECachePolicy UnknownFlag = ECachePolicy(1 << 16);
		CHECK(WriteToAnsiString<16>(UnknownFlag).ToView() == "None");
		CHECK(WriteToAnsiString<16>(ECachePolicy::Default | UnknownFlag).ToView() == "Default");
	}

	SECTION("AppendsToExistingText")
	{
		CHECK(WriteToAnsiString<32>("Policy=", ECachePolicy::Default, ';').ToView() == "Policy=Default;");
	}

	SECTION("WritesTheSameTextForEveryCharacterType")
	{
		constexpr ECachePolicy Policy = ECachePolicy::Local | ECachePolicy::SkipMeta;
		CHECK(WriteToUtf8String<16>(Policy).ToView() == UTF8TEXTVIEW("Local,SkipMeta"));
		CHECK(WriteToWideString<16>(Policy).ToView() == WIDETEXTVIEW("Local,SkipMeta"));
	}
}

TEST_CASE("DerivedData::CachePolicy::FromString", "[DerivedData]")
{
	SECTION("ParsesEveryFlag")
	{
		for (const FCachePolicyTextCase& Case : GCachePolicyTextCases)
		{
			CAPTURE(Case.Text);
			CHECK(ParseCachePolicy(MakeStringView(Case.Text)) == Case.Policy);
		}
	}

	SECTION("ParsesTokensInAnyOrder")
	{
		CHECK(ParseCachePolicy(ANSITEXTVIEW("SkipMeta,Default")) == (ECachePolicy::Default | ECachePolicy::SkipMeta));
		CHECK(ParseCachePolicy(ANSITEXTVIEW("NonDeterministic,KeepAlive,PartialRecord,SkipData,SkipMeta,Default")) ==
			(ECachePolicy::Default | ECachePolicy::SkipMeta | ECachePolicy::SkipData | ECachePolicy::PartialRecord |
				ECachePolicy::KeepAlive | ECachePolicy::NonDeterministic));
		CHECK(ParseCachePolicy(ANSITEXTVIEW("QueryRemote,Local")) ==
			(ECachePolicy::Query | ECachePolicy::StoreLocal));
	}

	SECTION("IgnoresRepeatedAndUnknownTokens")
	{
		CHECK(ParseCachePolicy(ANSITEXTVIEW("Local,Local")) == ECachePolicy::Local);
		CHECK(ParseCachePolicy(ANSITEXTVIEW("Default,Unknown")) == ECachePolicy::Default);
		CHECK(ParseCachePolicy(ANSITEXTVIEW("Unknown,Default")) == ECachePolicy::Default);
		CHECK(ParseCachePolicy(ANSITEXTVIEW("Unknown")) == ECachePolicy::None);
	}

	SECTION("ParsesEveryCharacterType")
	{
		constexpr ECachePolicy Policy = ECachePolicy::Local | ECachePolicy::SkipMeta;
		CHECK(ParseCachePolicy(ANSITEXTVIEW("Local,SkipMeta")) == Policy);
		CHECK(ParseCachePolicy(UTF8TEXTVIEW("Local,SkipMeta")) == Policy);
		CHECK(ParseCachePolicy(WIDETEXTVIEW("Local,SkipMeta")) == Policy);

		ECachePolicy Utf8Policy = ECachePolicy::None;
		CHECK(TryLexFromString(Utf8Policy, UTF8TEXTVIEW("Local,SkipMeta")));
		CHECK(Utf8Policy == Policy);

		ECachePolicy WidePolicy = ECachePolicy::None;
		CHECK(TryLexFromString(WidePolicy, WIDETEXTVIEW("Local,SkipMeta")));
		CHECK(WidePolicy == Policy);
	}

	SECTION("FailsOnEmptyText")
	{
		ECachePolicy Policy = ECachePolicy::Default;
		CHECK_FALSE(TryLexFromString(Policy, FUtf8StringView()));
		CHECK(Policy == ECachePolicy::None);

		Policy = ECachePolicy::Default;
		CHECK_FALSE(TryLexFromString(Policy, FWideStringView()));
		CHECK(Policy == ECachePolicy::None);
	}
}

TEST_CASE("DerivedData::CacheRecordPolicy::Uniform", "[DerivedData]")
{
	const FValueId Id = FValueId::FromName(ANSITEXTVIEW("Value"));

	SECTION("DefaultPolicy")
	{
		const FCacheRecordPolicy Policy;
		CHECK(Policy.IsDefault());
		CHECK(Policy.IsUniform());
		CHECK(Policy.GetRecordPolicy() == ECachePolicy::Default);
		CHECK(Policy.GetBasePolicy() == ECachePolicy::Default);
		CHECK(Policy.GetValuePolicy(Id) == ECachePolicy::Default);
		CHECK(Policy.GetValuePolicies().IsEmpty());
	}

	SECTION("RecordOnlyFlagsAreMaskedOutOfValues")
	{
		const FCacheRecordPolicy Policy(
			ECachePolicy::Local | ECachePolicy::SkipMeta | ECachePolicy::KeepAlive | ECachePolicy::SkipData);
		CHECK_FALSE(Policy.IsDefault());
		CHECK(Policy.IsUniform());
		CHECK(Policy.GetRecordPolicy() == (ECachePolicy::Local | ECachePolicy::SkipMeta | ECachePolicy::KeepAlive | ECachePolicy::SkipData));
		CHECK(Policy.GetBasePolicy() == (ECachePolicy::Local | ECachePolicy::SkipMeta | ECachePolicy::KeepAlive | ECachePolicy::SkipData));
		CHECK(Policy.GetValuePolicy(Id) == (ECachePolicy::Local | ECachePolicy::SkipData));
	}

	SECTION("BuilderWithNoValuePolicies")
	{
		FCacheRecordPolicyBuilder Builder(ECachePolicy::Default | ECachePolicy::SkipMeta);
		const FCacheRecordPolicy Policy = Builder.Build();
		CHECK(Policy.IsUniform());
		CHECK(Policy.GetRecordPolicy() == (ECachePolicy::Default | ECachePolicy::SkipMeta));
		CHECK(Policy.GetValuePolicy(Id) == ECachePolicy::Default);
	}

	SECTION("BuilderSkipsValuePoliciesMatchingTheBasePolicy")
	{
		FCacheRecordPolicyBuilder Builder(ECachePolicy::Default | ECachePolicy::SkipMeta);
		Builder.AddValuePolicy(Id, ECachePolicy::Default);
		const FCacheRecordPolicy Policy = Builder.Build();
		CHECK(Policy.IsUniform());
		CHECK(Policy.GetValuePolicies().IsEmpty());
		CHECK(Policy.GetRecordPolicy() == (ECachePolicy::Default | ECachePolicy::SkipMeta));
	}
}

TEST_CASE("DerivedData::CacheRecordPolicy::ValuePolicies", "[DerivedData]")
{
	const FValueId Id0 = FValueId::FromName(ANSITEXTVIEW("0"));
	const FValueId Id1 = FValueId::FromName(ANSITEXTVIEW("1"));
	const FValueId Id2 = FValueId::FromName(ANSITEXTVIEW("2"));

	FCacheRecordPolicyBuilder Builder(ECachePolicy::Default);
	Builder.AddValuePolicy(Id2, ECachePolicy::Local);
	Builder.AddValuePolicy(Id0, ECachePolicy::None);
	Builder.AddValuePolicy(Id1, ECachePolicy::Default | ECachePolicy::SkipData);
	const FCacheRecordPolicy Policy = Builder.Build();

	CHECK_FALSE(Policy.IsUniform());
	CHECK_FALSE(Policy.IsDefault());
	CHECK(Policy.GetValuePolicy(Id0) == ECachePolicy::None);
	CHECK(Policy.GetValuePolicy(Id1) == (ECachePolicy::Default | ECachePolicy::SkipData));
	CHECK(Policy.GetValuePolicy(Id2) == ECachePolicy::Local);
	CHECK(Policy.GetValuePolicy(FValueId::FromName(ANSITEXTVIEW("3"))) == ECachePolicy::Default);
	CHECK(Policy.GetRecordPolicy() == ECachePolicy::Default);
	CHECK(Policy.GetBasePolicy() == ECachePolicy::Default);

	const TConstArrayView<FCacheValuePolicy> Values = Policy.GetValuePolicies();
	REQUIRE(Values.Num() == 3);
	CHECK(Values[0].Id < Values[1].Id);
	CHECK(Values[1].Id < Values[2].Id);
}

TEST_CASE("DerivedData::CacheRecordPolicy::BuildKeepsRecordOnlyFlags", "[DerivedData]")
{
	const FValueId Id = FValueId::FromName(ANSITEXTVIEW("Value"));

	SECTION("SkipMeta")
	{
		FCacheRecordPolicyBuilder Builder(ECachePolicy::Default | ECachePolicy::SkipMeta);
		Builder.AddValuePolicy(Id, ECachePolicy::Default | ECachePolicy::SkipData);
		const FCacheRecordPolicy Policy = Builder.Build();
		CHECK_FALSE(Policy.IsUniform());
		CHECK(Policy.GetRecordPolicy() == (ECachePolicy::Default | ECachePolicy::SkipMeta));
		CHECK(Policy.GetBasePolicy() == (ECachePolicy::Default | ECachePolicy::SkipMeta));
		CHECK(Policy.GetValuePolicy(Id) == (ECachePolicy::Default | ECachePolicy::SkipData));
	}

	SECTION("EveryRecordOnlyFlag")
	{
		constexpr ECachePolicy BasePolicy = ECachePolicy::Default | ECachePolicy::SkipMeta |
			ECachePolicy::PartialRecord | ECachePolicy::KeepAlive;
		FCacheRecordPolicyBuilder Builder(BasePolicy);
		Builder.AddValuePolicy(Id, ECachePolicy::None);
		const FCacheRecordPolicy Policy = Builder.Build();
		CHECK(Policy.GetRecordPolicy() == BasePolicy);
		CHECK(Policy.GetBasePolicy() == BasePolicy);
		CHECK(Policy.GetValuePolicy(Id) == ECachePolicy::None);
	}

	SECTION("SkipDataIsStillCombinedAcrossValues")
	{
		FCacheRecordPolicyBuilder Builder(ECachePolicy::Default | ECachePolicy::SkipData | ECachePolicy::SkipMeta);
		Builder.AddValuePolicy(Id, ECachePolicy::Default);
		const FCacheRecordPolicy Policy = Builder.Build();
		CHECK(Policy.GetRecordPolicy() == (ECachePolicy::Default | ECachePolicy::SkipMeta));
	}

	SECTION("NonDeterministicIsStillCombinedAcrossValues")
	{
		FCacheRecordPolicyBuilder Builder(ECachePolicy::Default | ECachePolicy::NonDeterministic | ECachePolicy::SkipMeta);
		Builder.AddValuePolicy(Id, ECachePolicy::Default);
		const FCacheRecordPolicy Policy = Builder.Build();
		CHECK(Policy.GetRecordPolicy() == (ECachePolicy::Default | ECachePolicy::SkipMeta));
	}
}

TEST_CASE("DerivedData::CacheRecordPolicy::Transform", "[DerivedData]")
{
	const FValueId Id = FValueId::FromName(ANSITEXTVIEW("Value"));
	const auto AddSkipData = [](ECachePolicy Policy) { return Policy | ECachePolicy::SkipData; };

	SECTION("Uniform")
	{
		const FCacheRecordPolicy Policy =
			FCacheRecordPolicy(ECachePolicy::Default | ECachePolicy::SkipMeta).Transform(AddSkipData);
		CHECK(Policy.IsUniform());
		CHECK(Policy.GetRecordPolicy() == (ECachePolicy::Default | ECachePolicy::SkipMeta | ECachePolicy::SkipData));
		CHECK(Policy.GetValuePolicy(Id) == (ECachePolicy::Default | ECachePolicy::SkipData));
	}

	SECTION("WithValuePolicies")
	{
		FCacheRecordPolicyBuilder Builder(ECachePolicy::Default | ECachePolicy::SkipMeta | ECachePolicy::KeepAlive);
		Builder.AddValuePolicy(Id, ECachePolicy::Local);
		const FCacheRecordPolicy Policy = Builder.Build().Transform(AddSkipData);
		CHECK_FALSE(Policy.IsUniform());
		CHECK(Policy.GetRecordPolicy() == (ECachePolicy::Default | ECachePolicy::SkipData | ECachePolicy::SkipMeta | ECachePolicy::KeepAlive));
		CHECK(Policy.GetBasePolicy() == (ECachePolicy::Default | ECachePolicy::SkipData | ECachePolicy::SkipMeta | ECachePolicy::KeepAlive));
		CHECK(Policy.GetValuePolicy(Id) == (ECachePolicy::Local | ECachePolicy::SkipData));
	}
}

TEST_CASE("DerivedData::CachePolicy::ApplySkipPolicyToValue", "[DerivedData]")
{
	const FValueId Id = FValueId::FromName(ANSITEXTVIEW("Value"));
	const FValue Value = CreateCachePolicyTestValue(0);
	REQUIRE(Value.HasData());

	CHECK(ApplySkipPolicy(Value, ECachePolicy::Default).HasData());
	CHECK(ApplySkipPolicy(Value, ECachePolicy::Default | ECachePolicy::SkipMeta).HasData());
	CHECK_FALSE(ApplySkipPolicy(Value, ECachePolicy::SkipData).HasData());
	CHECK_FALSE(ApplySkipPolicy(Value, ECachePolicy::Default | ECachePolicy::SkipData).HasData());
	CHECK(ApplySkipPolicy(Value, ECachePolicy::Default | ECachePolicy::SkipData).GetRawHash() == Value.GetRawHash());
	CHECK(ApplySkipPolicy(Value, ECachePolicy::Default | ECachePolicy::SkipData).GetRawSize() == Value.GetRawSize());

	const FValueWithId ValueWithId(Id, Value);
	CHECK(ApplySkipPolicy(ValueWithId, ECachePolicy::Default).HasData());
	CHECK_FALSE(ApplySkipPolicy(ValueWithId, ECachePolicy::Default | ECachePolicy::SkipData).HasData());
	CHECK(ApplySkipPolicy(ValueWithId, ECachePolicy::Default | ECachePolicy::SkipData).GetId() == Id);
}

TEST_CASE("DerivedData::CachePolicy::ApplySkipPolicyToRecord", "[DerivedData]")
{
	const FCacheKey Key{FCacheBucket(ANSITEXTVIEW("Test")), FIoHash::HashBuffer(MakeMemoryView<uint8>({0, 1, 2}))};
	const FValueId Id0 = FValueId::FromName(ANSITEXTVIEW("0"));
	const FValueId Id1 = FValueId::FromName(ANSITEXTVIEW("1"));
	const FCbObject Meta = CreateCachePolicyTestMeta();
	const FCacheRecord Record = [&Key, &Id0, &Id1, &Meta]
	{
		FCacheRecordBuilder Builder(Key);
		Builder.SetMeta(CopyTemp(Meta));
		Builder.AddValue(Id0, CreateCachePolicyTestValue(0));
		Builder.AddValue(Id1, CreateCachePolicyTestValue(1));
		return Builder.Build();
	}();

	SECTION("KeepsEverythingWithNoSkipFlags")
	{
		const FCacheRecord Result = ApplySkipPolicy(Record, ECachePolicy::Default);
		CHECK(Result.GetMeta().GetHash() == Meta.GetHash());
		CHECK(Result.GetValue(Id0).HasData());
		CHECK(Result.GetValue(Id1).HasData());
	}

	SECTION("SkipsMeta")
	{
		const FCacheRecord Result = ApplySkipPolicy(Record, ECachePolicy::Default | ECachePolicy::SkipMeta);
		CHECK(!Result.GetMeta());
		CHECK(Result.GetValue(Id0).HasData());
		CHECK(Result.GetValue(Id1).HasData());
	}

	SECTION("SkipsData")
	{
		const FCacheRecord Result = ApplySkipPolicy(Record, ECachePolicy::Default | ECachePolicy::SkipData);
		CHECK(Result.GetMeta().GetHash() == Meta.GetHash());
		CHECK_FALSE(Result.GetValue(Id0).HasData());
		CHECK_FALSE(Result.GetValue(Id1).HasData());
		CHECK(Result.GetValue(Id0).GetRawHash() == Record.GetValue(Id0).GetRawHash());
		CHECK(Result.GetValue(Id1).GetRawHash() == Record.GetValue(Id1).GetRawHash());
	}

	SECTION("SkipsDataForOneValue")
	{
		FCacheRecordPolicyBuilder Builder(ECachePolicy::Default);
		Builder.AddValuePolicy(Id0, ECachePolicy::Query | ECachePolicy::SkipData);
		const FCacheRecord Result = ApplySkipPolicy(Record, Builder.Build());
		CHECK(Result.GetMeta().GetHash() == Meta.GetHash());
		CHECK_FALSE(Result.GetValue(Id0).HasData());
		CHECK(Result.GetValue(Id1).HasData());
	}

	SECTION("SkipsMetaWithValuePolicies")
	{
		FCacheRecordPolicyBuilder Builder(ECachePolicy::Default | ECachePolicy::SkipMeta);
		Builder.AddValuePolicy(Id0, ECachePolicy::Default | ECachePolicy::SkipData);
		const FCacheRecord Result = ApplySkipPolicy(Record, Builder.Build());
		CHECK(!Result.GetMeta());
		CHECK_FALSE(Result.GetValue(Id0).HasData());
		CHECK(Result.GetValue(Id1).HasData());
	}

	SECTION("KeepsRecordWithNothingToSkip")
	{
		FCacheRecordBuilder RecordBuilder(Key);
		RecordBuilder.AddValue(Id0, CreateCachePolicyTestValue(0).RemoveData());
		const FCacheRecord SkippedRecord = RecordBuilder.Build();

		FCacheRecordPolicyBuilder PolicyBuilder(ECachePolicy::Default | ECachePolicy::SkipMeta);
		PolicyBuilder.AddValuePolicy(Id0, ECachePolicy::Default | ECachePolicy::SkipData);
		const FCacheRecord Result = ApplySkipPolicy(SkippedRecord, PolicyBuilder.Build());
		CHECK(!Result.GetMeta());
		CHECK_FALSE(Result.GetValue(Id0).HasData());
		CHECK(Result.GetValues().Num() == 1);
	}
}

} // UE::DerivedData

#endif // WITH_LOW_LEVEL_TESTS
