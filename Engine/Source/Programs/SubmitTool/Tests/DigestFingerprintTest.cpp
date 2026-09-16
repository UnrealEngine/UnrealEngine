// Copyright Epic Games, Inc. All Rights Reserved.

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
	static constexpr uint64 TwoFilesAndADelete = 0xF7F8A370D7A54A45ull;
	static constexpr uint64 DeleteOnly = 0xF8A03C3B90AFE718ull;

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

	CHECK_EQUALS(TEXT("Empty set succeeds"), FSubmitToolCoreUtils::TryHashShelfDigests(Files, Fingerprint), true);
	CHECK_EQUALS(TEXT("Empty set hashes to zero"), Fingerprint, 0ull);
}

GROUP_TEST_CASE("DigestFingerprintTest", "SubmitTool::FSubmitToolCoreUtils::TryHashShelfDigests::SingleFile", "[SubmitTool][SubmitToolCore][FSubmitToolCoreUtils]")
{
	const TArray<FSCFileRef> Files = { MakeShelvedFile(PathA, DigestA) };
	uint64 Fingerprint = 0;

	CHECK_EQUALS(TEXT("Single file succeeds"), FSubmitToolCoreUtils::TryHashShelfDigests(Files, Fingerprint), true);
	CHECK_EQUALS(TEXT("Single file matches the golden value"), Fingerprint, SingleFile);
}

GROUP_TEST_CASE("DigestFingerprintTest", "SubmitTool::FSubmitToolCoreUtils::TryHashShelfDigests::OrderDoesNotMatter", "[SubmitTool][SubmitToolCore][FSubmitToolCoreUtils]")
{
	const TArray<FSCFileRef> Forward = { MakeShelvedFile(PathA, DigestA), MakeShelvedFile(PathB, DigestB) };
	const TArray<FSCFileRef> Reversed = { MakeShelvedFile(PathB, DigestB), MakeShelvedFile(PathA, DigestA) };

	uint64 ForwardFingerprint = 0;
	uint64 ReversedFingerprint = 0;

	CHECK_EQUALS(TEXT("Forward order succeeds"), FSubmitToolCoreUtils::TryHashShelfDigests(Forward, ForwardFingerprint), true);
	CHECK_EQUALS(TEXT("Reversed order succeeds"), FSubmitToolCoreUtils::TryHashShelfDigests(Reversed, ReversedFingerprint), true);

	CHECK_EQUALS(TEXT("Two files match the golden value"), ForwardFingerprint, TwoFiles);
	CHECK_EQUALS(TEXT("Reversed order gives the same fingerprint"), ReversedFingerprint, TwoFiles);
}

GROUP_TEST_CASE("DigestFingerprintTest", "SubmitTool::FSubmitToolCoreUtils::TryHashShelfDigests::DigestIsBoundToItsPath", "[SubmitTool][SubmitToolCore][FSubmitToolCoreUtils]")
{
	// Same two digests, exchanged between the two paths. Hashing digests alone would collide here.
	const TArray<FSCFileRef> Swapped = { MakeShelvedFile(PathA, DigestB), MakeShelvedFile(PathB, DigestA) };
	uint64 Fingerprint = 0;

	CHECK_EQUALS(TEXT("Swapped set succeeds"), FSubmitToolCoreUtils::TryHashShelfDigests(Swapped, Fingerprint), true);
	CHECK_EQUALS(TEXT("Swapping contents between paths changes the fingerprint"), Fingerprint, SwappedDigests);
}

GROUP_TEST_CASE("DigestFingerprintTest", "SubmitTool::FSubmitToolCoreUtils::TryHashShelfDigests::DeletesContributeTheirPath", "[SubmitTool][SubmitToolCore][FSubmitToolCoreUtils]")
{
	const TArray<FSCFileRef> WithDelete =
	{
		MakeShelvedFile(PathA, DigestA),
		MakeShelvedFile(PathGone, FString(), ESCFileState::Delete),
		MakeShelvedFile(PathB, DigestB)
	};
	uint64 Fingerprint = 0;

	CHECK_EQUALS(TEXT("A digestless delete does not fail the hash"), FSubmitToolCoreUtils::TryHashShelfDigests(WithDelete, Fingerprint), true);
	CHECK_EQUALS(TEXT("A deleted file moves the fingerprint"), Fingerprint, TwoFilesAndADelete);
}

GROUP_TEST_CASE("DigestFingerprintTest", "SubmitTool::FSubmitToolCoreUtils::TryHashShelfDigests::DeleteOnlyShelfIsNotEmpty", "[SubmitTool][SubmitToolCore][FSubmitToolCoreUtils]")
{
	const TArray<FSCFileRef> OnlyDelete = { MakeShelvedFile(PathGone, FString(), ESCFileState::Delete) };
	uint64 Fingerprint = 0;

	CHECK_EQUALS(TEXT("A delete only shelf hashes"), FSubmitToolCoreUtils::TryHashShelfDigests(OnlyDelete, Fingerprint), true);
	CHECK_EQUALS(TEXT("A delete only shelf does not read as empty"), Fingerprint, DeleteOnly);
}

GROUP_TEST_CASE("DigestFingerprintTest", "SubmitTool::FSubmitToolCoreUtils::TryHashShelfDigests::FailsOnUnfetchedDigest", "[SubmitTool][SubmitToolCore][FSubmitToolCoreUtils]")
{
	// An edit with no digest means it was never fetched, or a reshelve cleared it.
	const TArray<FSCFileRef> Incomplete = { MakeShelvedFile(PathA, DigestA), MakeShelvedFile(PathB, FString()) };
	uint64 Fingerprint = 0;

	CHECK_EQUALS(TEXT("A missing digest fails rather than hashing a subset"), FSubmitToolCoreUtils::TryHashShelfDigests(Incomplete, Fingerprint), false);
}

GROUP_TEST_CASE("DigestFingerprintTest", "SubmitTool::FSubmitToolCoreUtils::TryHashShelfDigests::CaseIsNormalized", "[SubmitTool][SubmitToolCore][FSubmitToolCoreUtils]")
{
	const TArray<FSCFileRef> LowerDigest = { MakeShelvedFile(PathA, DigestA.ToLower()) };
	const TArray<FSCFileRef> UpperPath = { MakeShelvedFile(PathA.ToUpper(), DigestA) };

	uint64 LowerDigestFingerprint = 0;
	uint64 UpperPathFingerprint = 0;

	CHECK_EQUALS(TEXT("Lowercase digest set succeeds"), FSubmitToolCoreUtils::TryHashShelfDigests(LowerDigest, LowerDigestFingerprint), true);
	CHECK_EQUALS(TEXT("Uppercase path set succeeds"), FSubmitToolCoreUtils::TryHashShelfDigests(UpperPath, UpperPathFingerprint), true);

	CHECK_EQUALS(TEXT("Lowercase digest hex hashes the same"), LowerDigestFingerprint, SingleFile);
	CHECK_EQUALS(TEXT("Uppercase depot path hashes the same"), UpperPathFingerprint, SingleFile);
}

GROUP_TEST_CASE("DigestFingerprintTest", "SubmitTool::FSubmitToolCoreUtils::TryHashShelfDigests::MultiplicityCounts", "[SubmitTool][SubmitToolCore][FSubmitToolCoreUtils]")
{
	// Addition is a multiset hash, so a repeated pair is not the same as a single one.
	const TArray<FSCFileRef> Twice = { MakeShelvedFile(PathA, DigestA), MakeShelvedFile(PathA, DigestA) };
	uint64 Fingerprint = 0;

	CHECK_EQUALS(TEXT("Duplicate set succeeds"), FSubmitToolCoreUtils::TryHashShelfDigests(Twice, Fingerprint), true);
	CHECK_EQUALS(TEXT("The same pair twice differs from once"), Fingerprint, DuplicatePair);
}

#endif
