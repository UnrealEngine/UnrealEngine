// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#if WITH_TESTS

#include "Containers/Array.h"
#include "Containers/ArrayView.h"
#include "CoreTypes.h"
#include "Tests/TestHarnessAdapter.h"
#include "Tests/TraceServicesTestCommon.h"
#include "Tests/TraceServicesTestNames.h"

namespace UE::Insights::Tests
{

TEST_CASE_NAMED(
	FSymbolBuildIdMatchTest,
	TRACESERVICES_TEST_NAME("SymbolBuildIdMatch"),
	"[EditorContext][ProgramContext][EngineFilter]")
{
	using namespace TraceServices;

	TArray<uint8> BuildId20;
	TArray<uint8> OtherBuildId20;
	TArray<uint8> BuildId32;
	for (uint8 Index = 0; Index < 32; ++Index)
	{
		BuildId32.Add(static_cast<uint8>(Index + 1));
	}
	BuildId20.Append(BuildId32.GetData(), 20);
	OtherBuildId20 = BuildId20;
	OtherBuildId20[19] ^= 0xFF;

	TArray<uint8> BuildId16(BuildId20.GetData(), 16);
	TArray<uint8> OtherBuildId16(OtherBuildId20.GetData(), 16);
	OtherBuildId16[0] ^= 0xFF;

	TArray<uint8> PaddedImageId16 = BuildId16;
	PaddedImageId16.AddZeroed(4);
	TArray<uint8> NotPaddedImageId16 = BuildId16;
	NotPaddedImageId16.Append({ 1, 0, 0, 0 });

	CHECK_MESSAGE(TEXT("Same 20 byte build id matches"), TestCommon::MatchBuildId(BuildId20, BuildId20));
	CHECK_FALSE_MESSAGE(TEXT("Different 20 byte build id does not match"), TestCommon::MatchBuildId(BuildId20, OtherBuildId20));
	CHECK_MESSAGE(TEXT("Same 16 byte build id matches"), TestCommon::MatchBuildId(BuildId16, BuildId16));
	CHECK_FALSE_MESSAGE(TEXT("Different 16 byte build id does not match"), TestCommon::MatchBuildId(BuildId16, OtherBuildId16));
	CHECK_MESSAGE(TEXT("16 byte build id matches a zero padded 20 byte image id"), TestCommon::MatchBuildId(PaddedImageId16, BuildId16));
	CHECK_FALSE_MESSAGE(TEXT("Different 16 byte build id does not match a zero padded 20 byte image id"), TestCommon::MatchBuildId(PaddedImageId16, OtherBuildId16));
	CHECK_FALSE_MESSAGE(TEXT("16 byte build id does not match a 20 byte image id with a non zero tail"), TestCommon::MatchBuildId(NotPaddedImageId16, BuildId16));
	CHECK_MESSAGE(TEXT("32 byte build id matches the 20 byte image id it was truncated to"), TestCommon::MatchBuildId(BuildId20, BuildId32));
	CHECK_FALSE_MESSAGE(TEXT("32 byte build id does not match a different 20 byte image id"), TestCommon::MatchBuildId(OtherBuildId20, BuildId32));
	CHECK_MESSAGE(TEXT("Missing build id is accepted"), TestCommon::MatchBuildId(BuildId20, TConstArrayView<uint8>()));

	TArray<uint8> ZeroImageId20;
	ZeroImageId20.AddZeroed(20);
	CHECK_MESSAGE(TEXT("Unknown all zero image id is accepted"), TestCommon::MatchBuildId(ZeroImageId20, BuildId20));
}

} // namespace UE::Insights::Tests

#endif // WITH_TESTS
