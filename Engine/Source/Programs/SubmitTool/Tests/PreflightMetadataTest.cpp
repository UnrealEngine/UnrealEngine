// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#if WITH_LOW_LEVEL_TESTS

#include "TestHarness.h"
#include "TestCommon/Expectations.h"

#include "Models/PreflightData.h"

namespace PreflightMetadataTestConstants
{
	static const FString FingerprintKey = TEXT("ShelfFingerprint");
	static const FString FingerprintValue = TEXT("v1:F7F8A370D7A54A45:3");

	static FPreflightData MakePreflight(std::initializer_list<FString> InMetadata)
	{
		FPreflightData Preflight;
		Preflight.Metadata = TArray<FString>(InMetadata);
		return Preflight;
	}
}

using namespace PreflightMetadataTestConstants;

GROUP_TEST_CASE("PreflightMetadataTest", "SubmitTool::FPreflightData::TryGetMetadataValue::NoMetadata", "[SubmitTool][SubmitToolCore][FPreflightData]")
{
	const FPreflightData Preflight;
	FString Value;

	CHECK_EQUALS(TEXT("A job with no metadata returns nothing"), Preflight.TryGetMetadataValue(FingerprintKey, Value), false);
}

GROUP_TEST_CASE("PreflightMetadataTest", "SubmitTool::FPreflightData::TryGetMetadataValue::PicksTheNamedEntry", "[SubmitTool][SubmitToolCore][FPreflightData]")
{
	const FPreflightData Preflight = MakePreflight({ TEXT("SomethingElse=ignore me"), TEXT("ShelfFingerprint=v1:F7F8A370D7A54A45:3") });
	FString Value;

	CHECK_EQUALS(TEXT("The named entry is found among others"), Preflight.TryGetMetadataValue(FingerprintKey, Value), true);
	CHECK_EQUALS(TEXT("The matching entry's value is returned"), Value, FingerprintValue);
}

GROUP_TEST_CASE("PreflightMetadataTest", "SubmitTool::FPreflightData::TryGetMetadataValue::KeyIsCaseInsensitive", "[SubmitTool][SubmitToolCore][FPreflightData]")
{
	const FPreflightData Preflight = MakePreflight({ TEXT("shelffingerprint=v1:F7F8A370D7A54A45:3") });
	FString Value;

	CHECK_EQUALS(TEXT("Metadata keys match regardless of case"), Preflight.TryGetMetadataValue(FingerprintKey, Value), true);
	CHECK_EQUALS(TEXT("The value is returned verbatim"), Value, FingerprintValue);
}

GROUP_TEST_CASE("PreflightMetadataTest", "SubmitTool::FPreflightData::TryGetMetadataValue::OtherProducersAreIgnored", "[SubmitTool][SubmitToolCore][FPreflightData]")
{
	const FPreflightData Preflight = MakePreflight({ TEXT("SomethingElse=ignore me") });
	FString Value;

	CHECK_EQUALS(TEXT("Another producer's entry is not mistaken for ours"), Preflight.TryGetMetadataValue(FingerprintKey, Value), false);
}

GROUP_TEST_CASE("PreflightMetadataTest", "SubmitTool::FPreflightData::TryGetMetadataValue::ValueKeepsLaterSeparators", "[SubmitTool][SubmitToolCore][FPreflightData]")
{
	// The payload is colon delimited, but a value is free to contain '=' too; only the first splits.
	const FPreflightData Preflight = MakePreflight({ TEXT("ShelfFingerprint=a=b") });
	FString Value;

	CHECK_EQUALS(TEXT("Only the first separator splits the entry"), Preflight.TryGetMetadataValue(FingerprintKey, Value), true);
	CHECK_EQUALS(TEXT("The remainder is kept intact"), Value, FString(TEXT("a=b")));
}

GROUP_TEST_CASE("PreflightMetadataTest", "SubmitTool::FPreflightData::TryGetMetadataValue::EntryWithoutSeparatorIsSkipped", "[SubmitTool][SubmitToolCore][FPreflightData]")
{
	const FPreflightData Preflight = MakePreflight({ TEXT("ShelfFingerprint"), TEXT("ShelfFingerprint=v1:F7F8A370D7A54A45:3") });
	FString Value;

	CHECK_EQUALS(TEXT("A malformed entry does not match"), Preflight.TryGetMetadataValue(FingerprintKey, Value), true);
	CHECK_EQUALS(TEXT("The well formed entry is used instead"), Value, FingerprintValue);
}

#endif
