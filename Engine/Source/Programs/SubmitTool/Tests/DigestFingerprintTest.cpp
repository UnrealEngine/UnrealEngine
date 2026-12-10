// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#if WITH_LOW_LEVEL_TESTS

#include "TestHarness.h"
#include "TestCommon/Expectations.h"

#include "Models/SCFile.h"
#include "SubmitToolCoreUtils.h"

// These values pin the byte encoding shared with the Horde C# implementation. A change here means
// the two sides no longer agree, so update both or neither.
namespace DigestFingerprintTestConstants
{
	static const FString PathA = TEXT("//depot/main/Source/Foo.cpp");
	static const FString PathB = TEXT("//depot/main/Source/Bar.cpp");
	static const FString PathGone = TEXT("//depot/main/Source/Gone.cpp");

	static const FString DigestA = TEXT("C3A32D01AF44F245C593E2BF09F69B95");
	static const FString DigestB = TEXT("0123456789ABCDEF0123456789ABCDEF");

	static constexpr uint64 SingleFile = 0xD392F92225C1E4D8ull;
	static constexpr uint64 TwoFiles = 0xFF58673546F5632Dull;
	static constexpr uint64 SwappedDigests = 0xD32DE856121E891Eull;
	static constexpr uint64 DuplicatePair = 0xA725F2444B83C9B0ull;
	static constexpr uint64 DeleteOnly = 0xF8A03C3B90AFE718ull;

	// CROSS LANGUAGE GOLDEN. ShelfFingerprintTests.cs asserts this same literal for the same
	// fixture, so a divergence fails on both sides instead of leaving each suite green.
	static constexpr uint64 TwoFilesAndADelete = 0xF7F8A370D7A54A45ull;
	static const FString TwoFilesAndADeletePayload = TEXT("v1:F7F8A370D7A54A45:3");

	static FSCFileRef MakeShelvedFile(const FString& InDepotPath, const FString& InDigest, ESCFileState InState = ESCFileState::Edit)
	{
		return MakeShared<FSCFile>(FString(), InDepotPath, InState, FString(), FString(), InDigest);
	}
}

using namespace DigestFingerprintTestConstants;

GROUP_TEST_CASE("DigestFingerprintTest", "SubmitTool::FSubmitToolCoreUtils::TryHashShelfDigests::EmptySet", "[SubmitTool][SubmitToolCore][FSubmitToolCoreUtils]")
{
	const TArray<FSCFileRef> Files;
	uint64 Fingerprint = 1;
	int32 FileCount = 1;

	CHECK_EQUALS(TEXT("Empty set succeeds"), FSubmitToolCoreUtils::TryHashShelfDigests(Files, Fingerprint, FileCount), true);
	CHECK_EQUALS(TEXT("Empty set hashes to zero"), Fingerprint, 0ull);
	CHECK_EQUALS(TEXT("Empty set counts no files"), FileCount, 0);
}

GROUP_TEST_CASE("DigestFingerprintTest", "SubmitTool::FSubmitToolCoreUtils::TryHashShelfDigests::SingleFile", "[SubmitTool][SubmitToolCore][FSubmitToolCoreUtils]")
{
	const TArray<FSCFileRef> Files = { MakeShelvedFile(PathA, DigestA) };
	uint64 Fingerprint = 0;
	int32 FileCount = 0;

	CHECK_EQUALS(TEXT("Single file succeeds"), FSubmitToolCoreUtils::TryHashShelfDigests(Files, Fingerprint, FileCount), true);
	CHECK_EQUALS(TEXT("Single file matches the golden value"), Fingerprint, SingleFile);
	CHECK_EQUALS(TEXT("Single file counts one"), FileCount, 1);
}

GROUP_TEST_CASE("DigestFingerprintTest", "SubmitTool::FSubmitToolCoreUtils::TryHashShelfDigests::OrderDoesNotMatter", "[SubmitTool][SubmitToolCore][FSubmitToolCoreUtils]")
{
	const TArray<FSCFileRef> Forward = { MakeShelvedFile(PathA, DigestA), MakeShelvedFile(PathB, DigestB) };
	const TArray<FSCFileRef> Reversed = { MakeShelvedFile(PathB, DigestB), MakeShelvedFile(PathA, DigestA) };

	uint64 ForwardFingerprint = 0;
	uint64 ReversedFingerprint = 0;
	int32 ForwardCount = 0;
	int32 ReversedCount = 0;

	CHECK_EQUALS(TEXT("Forward order succeeds"), FSubmitToolCoreUtils::TryHashShelfDigests(Forward, ForwardFingerprint, ForwardCount), true);
	CHECK_EQUALS(TEXT("Reversed order succeeds"), FSubmitToolCoreUtils::TryHashShelfDigests(Reversed, ReversedFingerprint, ReversedCount), true);

	CHECK_EQUALS(TEXT("Two files match the golden value"), ForwardFingerprint, TwoFiles);
	CHECK_EQUALS(TEXT("Reversed order gives the same fingerprint"), ReversedFingerprint, TwoFiles);
	CHECK_EQUALS(TEXT("Order does not change the count"), ReversedCount, ForwardCount);
}

GROUP_TEST_CASE("DigestFingerprintTest", "SubmitTool::FSubmitToolCoreUtils::TryHashShelfDigests::DigestIsBoundToItsPath", "[SubmitTool][SubmitToolCore][FSubmitToolCoreUtils]")
{
	// Same two digests, exchanged between the two paths. Hashing digests alone would collide here.
	const TArray<FSCFileRef> Swapped = { MakeShelvedFile(PathA, DigestB), MakeShelvedFile(PathB, DigestA) };
	uint64 Fingerprint = 0;
	int32 FileCount = 0;

	CHECK_EQUALS(TEXT("Swapped set succeeds"), FSubmitToolCoreUtils::TryHashShelfDigests(Swapped, Fingerprint, FileCount), true);
	CHECK_EQUALS(TEXT("Swapping contents between paths changes the fingerprint"), Fingerprint, SwappedDigests);
}

GROUP_TEST_CASE("DigestFingerprintTest", "SubmitTool::FSubmitToolCoreUtils::TryHashShelfDigests::DeletesContributeTheirPath", "[SubmitTool][SubmitToolCore][FSubmitToolCoreUtils]")
{
	// The cross language fixture. Keep in step with ShelfFingerprintTests.cs.
	const TArray<FSCFileRef> WithDelete =
	{
		MakeShelvedFile(PathA, DigestA),
		MakeShelvedFile(PathGone, FString(), ESCFileState::Delete),
		MakeShelvedFile(PathB, DigestB)
	};
	uint64 Fingerprint = 0;
	int32 FileCount = 0;

	CHECK_EQUALS(TEXT("A digestless delete does not fail the hash"), FSubmitToolCoreUtils::TryHashShelfDigests(WithDelete, Fingerprint, FileCount), true);
	CHECK_EQUALS(TEXT("A deleted file moves the fingerprint"), Fingerprint, TwoFilesAndADelete);
	CHECK_EQUALS(TEXT("A deleted file is counted"), FileCount, 3);
	CHECK_EQUALS(TEXT("The fixture serializes to the payload the Horde side publishes"), FSubmitToolCoreUtils::FormatShelfFingerprint(Fingerprint, FileCount), TwoFilesAndADeletePayload);
}

GROUP_TEST_CASE("DigestFingerprintTest", "SubmitTool::FSubmitToolCoreUtils::TryHashShelfDigests::DeleteOnlyShelfIsNotEmpty", "[SubmitTool][SubmitToolCore][FSubmitToolCoreUtils]")
{
	const TArray<FSCFileRef> OnlyDelete = { MakeShelvedFile(PathGone, FString(), ESCFileState::Delete) };
	uint64 Fingerprint = 0;
	int32 FileCount = 0;

	CHECK_EQUALS(TEXT("A delete only shelf hashes"), FSubmitToolCoreUtils::TryHashShelfDigests(OnlyDelete, Fingerprint, FileCount), true);
	CHECK_EQUALS(TEXT("A delete only shelf does not read as empty"), Fingerprint, DeleteOnly);
	CHECK_EQUALS(TEXT("A delete only shelf counts its file"), FileCount, 1);
}

GROUP_TEST_CASE("DigestFingerprintTest", "SubmitTool::FSubmitToolCoreUtils::TryHashShelfDigests::FailsOnUnfetchedDigest", "[SubmitTool][SubmitToolCore][FSubmitToolCoreUtils]")
{
	// An edit with no digest means it was never fetched, or a reshelve cleared it.
	const TArray<FSCFileRef> Incomplete = { MakeShelvedFile(PathA, DigestA), MakeShelvedFile(PathB, FString()) };
	uint64 Fingerprint = 0;
	int32 FileCount = 0;

	CHECK_EQUALS(TEXT("A missing digest fails rather than hashing a subset"), FSubmitToolCoreUtils::TryHashShelfDigests(Incomplete, Fingerprint, FileCount), false);
}

GROUP_TEST_CASE("DigestFingerprintTest", "SubmitTool::FSubmitToolCoreUtils::TryHashShelfDigests::CaseIsNormalized", "[SubmitTool][SubmitToolCore][FSubmitToolCoreUtils]")
{
	const TArray<FSCFileRef> LowerDigest = { MakeShelvedFile(PathA, DigestA.ToLower()) };
	const TArray<FSCFileRef> UpperPath = { MakeShelvedFile(PathA.ToUpper(), DigestA) };

	uint64 LowerDigestFingerprint = 0;
	uint64 UpperPathFingerprint = 0;
	int32 LowerDigestCount = 0;
	int32 UpperPathCount = 0;

	CHECK_EQUALS(TEXT("Lowercase digest set succeeds"), FSubmitToolCoreUtils::TryHashShelfDigests(LowerDigest, LowerDigestFingerprint, LowerDigestCount), true);
	CHECK_EQUALS(TEXT("Uppercase path set succeeds"), FSubmitToolCoreUtils::TryHashShelfDigests(UpperPath, UpperPathFingerprint, UpperPathCount), true);

	CHECK_EQUALS(TEXT("Lowercase digest hex hashes the same"), LowerDigestFingerprint, SingleFile);
	CHECK_EQUALS(TEXT("Uppercase depot path hashes the same"), UpperPathFingerprint, SingleFile);
}

GROUP_TEST_CASE("DigestFingerprintTest", "SubmitTool::FSubmitToolCoreUtils::TryHashShelfDigests::MultiplicityCounts", "[SubmitTool][SubmitToolCore][FSubmitToolCoreUtils]")
{
	// Addition is a multiset hash, so a repeated pair is not the same as a single one.
	const TArray<FSCFileRef> Twice = { MakeShelvedFile(PathA, DigestA), MakeShelvedFile(PathA, DigestA) };
	uint64 Fingerprint = 0;
	int32 FileCount = 0;

	CHECK_EQUALS(TEXT("Duplicate set succeeds"), FSubmitToolCoreUtils::TryHashShelfDigests(Twice, Fingerprint, FileCount), true);
	CHECK_EQUALS(TEXT("The same pair twice differs from once"), Fingerprint, DuplicatePair);
	CHECK_EQUALS(TEXT("Both entries are counted"), FileCount, 2);
}

GROUP_TEST_CASE("DigestFingerprintTest", "SubmitTool::FSubmitToolCoreUtils::ShelfFingerprintPayload::RoundTrips", "[SubmitTool][SubmitToolCore][FSubmitToolCoreUtils]")
{
	uint64 Fingerprint = 0;
	int32 FileCount = 0;

	CHECK_EQUALS(TEXT("The published payload parses"), FSubmitToolCoreUtils::TryParseShelfFingerprint(TwoFilesAndADeletePayload, Fingerprint, FileCount), true);
	CHECK_EQUALS(TEXT("The parsed fingerprint round trips"), Fingerprint, TwoFilesAndADelete);
	CHECK_EQUALS(TEXT("The parsed file count round trips"), FileCount, 3);
	CHECK_EQUALS(TEXT("Formatting the parsed values reproduces the payload"), FSubmitToolCoreUtils::FormatShelfFingerprint(Fingerprint, FileCount), TwoFilesAndADeletePayload);
}

GROUP_TEST_CASE("DigestFingerprintTest", "SubmitTool::FSubmitToolCoreUtils::ShelfFingerprintPayload::ZeroIsPadded", "[SubmitTool][SubmitToolCore][FSubmitToolCoreUtils]")
{
	CHECK_EQUALS(TEXT("A small fingerprint is zero padded to 16 digits"), FSubmitToolCoreUtils::FormatShelfFingerprint(1ull, 0), FString(TEXT("v1:0000000000000001:0")));
}

GROUP_TEST_CASE("DigestFingerprintTest", "SubmitTool::FSubmitToolCoreUtils::ShelfFingerprintPayload::RejectsUncomparablePayloads", "[SubmitTool][SubmitToolCore][FSubmitToolCoreUtils]")
{
	uint64 Fingerprint = 0;
	int32 FileCount = 0;

	// A future algorithm produces a value this build cannot compare against, so it must not be read as one.
	CHECK_EQUALS(TEXT("An unknown version is rejected"), FSubmitToolCoreUtils::TryParseShelfFingerprint(TEXT("v2:F7F8A370D7A54A45:3"), Fingerprint, FileCount), false);
	CHECK_EQUALS(TEXT("A bare hash without the version is rejected"), FSubmitToolCoreUtils::TryParseShelfFingerprint(TEXT("F7F8A370D7A54A45"), Fingerprint, FileCount), false);
	CHECK_EQUALS(TEXT("A truncated hash is rejected"), FSubmitToolCoreUtils::TryParseShelfFingerprint(TEXT("v1:F7F8A370:3"), Fingerprint, FileCount), false);
	CHECK_EQUALS(TEXT("A non numeric file count is rejected"), FSubmitToolCoreUtils::TryParseShelfFingerprint(TEXT("v1:F7F8A370D7A54A45:many"), Fingerprint, FileCount), false);
	CHECK_EQUALS(TEXT("An empty payload is rejected"), FSubmitToolCoreUtils::TryParseShelfFingerprint(FString(), Fingerprint, FileCount), false);
}

#endif
