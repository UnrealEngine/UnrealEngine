// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#if WITH_TESTS

#include "GenericPlatform/GenericConfigRules.h"

#include "Containers/Map.h"
#include "Containers/StringConv.h"
#include "Containers/UnrealString.h"
#include "Tests/TestHarnessAdapter.h"

#if WITH_LOW_LEVEL_TESTS
#include "TestCommon/Expectations.h"
#endif

namespace UE::WindowsConfigRules::Private
{
	// Defined in WindowsConfigRules.cpp
	void AddABBucketVars(TConstArrayView<uint8> RulesBytes, FStringView LoginId, TMap<FString, FString>& OutVars);
}

namespace UE::WindowsConfigRulesTest::Private
{
	using FABVars = TMap<FString, FString>;

	const TCHAR* const TestLoginId = TEXT("98f6d72a1ab049a4d749e0b4b761bd53");

	// Expected buckets per the hash contract: salt = lowercased name after SRC_ABBucket_, bucket = first 8 bytes of
	// SHA-256(UTF-8(salt + "." + LoginId)) read big-endian, mod 10000. Generated with Python hashlib, never by the code under
	// test, so a bug here can't produce its own expected values.
	struct FGoldenVector
	{
		const TCHAR* Token;
		const TCHAR* LoginId;
		int32 Bucket;
	};

	const FGoldenVector GoldenVectors[] =
	{
		{ TEXT("SRC_ABBucket_d3d12_residency"), TEXT("98f6d72a1ab049a4d749e0b4b761bd53"), 1032 },
		{ TEXT("SRC_ABBucket_d3d12_residency"), TEXT("b2441148033f871805a47b7d69dc23dc"), 3974 },
		{ TEXT("SRC_ABBucket_d3d12_residency"), TEXT("bb5b9c2f184b8c1ddb173d21d8e21e4d"), 4982 },
		{ TEXT("SRC_ABBucket_d3d12_residency"), TEXT("a4d4138ce9166cdd857c9e44532256b8"), 3720 },
		{ TEXT("SRC_ABBucket_d3d12_residency"), TEXT("79601741d66218d5eb08854c88dfe186"), 1972 },
		{ TEXT("SRC_ABBucket_d3d12_residency"), TEXT("042494f052cae3370873ca68795cd334"), 6089 },
		{ TEXT("SRC_ABBucket_d3d12_residency"), TEXT("4b74eef23dfd8cf7e2ba72f2b093c342"), 5439 },
		{ TEXT("SRC_ABBucket_d3d12_residency"), TEXT("bf08aa14eb5865738223f652ad91dbdd"), 7070 },
		{ TEXT("SRC_ABBucket_d3d12_residency"), TEXT("624356d164dfaafba276d4513a482283"), 1537 },
		{ TEXT("SRC_ABBucket_d3d12_residency"), TEXT("9464db51a9f9f9a85fc736e001e317c5"), 5012 },
		{ TEXT("SRC_ABBucket_foo"), TEXT("98f6d72a1ab049a4d749e0b4b761bd53"), 6551 },
		{ TEXT("SRC_ABBucket_foo"), TEXT("b2441148033f871805a47b7d69dc23dc"), 3361 },
		{ TEXT("SRC_ABBucket_foo"), TEXT("bb5b9c2f184b8c1ddb173d21d8e21e4d"), 584 },
		{ TEXT("SRC_ABBucket_foo"), TEXT("a4d4138ce9166cdd857c9e44532256b8"), 6356 },
		{ TEXT("SRC_ABBucket_foo"), TEXT("79601741d66218d5eb08854c88dfe186"), 9512 },
		{ TEXT("SRC_ABBucket_foo"), TEXT("042494f052cae3370873ca68795cd334"), 4840 },
		{ TEXT("SRC_ABBucket_foo"), TEXT("4b74eef23dfd8cf7e2ba72f2b093c342"), 3319 },
		{ TEXT("SRC_ABBucket_foo"), TEXT("bf08aa14eb5865738223f652ad91dbdd"), 5939 },
		{ TEXT("SRC_ABBucket_foo"), TEXT("624356d164dfaafba276d4513a482283"), 2156 },
		{ TEXT("SRC_ABBucket_foo"), TEXT("9464db51a9f9f9a85fc736e001e317c5"), 1679 },
		{ TEXT("SRC_ABBucket_foo_bar"), TEXT("98f6d72a1ab049a4d749e0b4b761bd53"), 2426 },
		{ TEXT("SRC_ABBucket_foo_bar"), TEXT("b2441148033f871805a47b7d69dc23dc"), 1353 },
		{ TEXT("SRC_ABBucket_foo_bar"), TEXT("bb5b9c2f184b8c1ddb173d21d8e21e4d"), 601 },
		{ TEXT("SRC_ABBucket_foo_bar"), TEXT("a4d4138ce9166cdd857c9e44532256b8"), 4407 },
		{ TEXT("SRC_ABBucket_foo_bar"), TEXT("79601741d66218d5eb08854c88dfe186"), 2195 },
		{ TEXT("SRC_ABBucket_foo_bar"), TEXT("042494f052cae3370873ca68795cd334"), 752 },
		{ TEXT("SRC_ABBucket_foo_bar"), TEXT("4b74eef23dfd8cf7e2ba72f2b093c342"), 7448 },
		{ TEXT("SRC_ABBucket_foo_bar"), TEXT("bf08aa14eb5865738223f652ad91dbdd"), 634 },
		{ TEXT("SRC_ABBucket_foo_bar"), TEXT("624356d164dfaafba276d4513a482283"), 4652 },
		{ TEXT("SRC_ABBucket_foo_bar"), TEXT("9464db51a9f9f9a85fc736e001e317c5"), 9605 },
		{ TEXT("SRC_ABBucket_Foo_BAR"), TEXT("98f6d72a1ab049a4d749e0b4b761bd53"), 2426 },
	};

	static TConstArrayView<uint8> RulesView(const ANSICHAR* Rules)
	{
		return TConstArrayView<uint8>(reinterpret_cast<const uint8*>(Rules), FCStringAnsi::Strlen(Rules));
	}

	static FABVars BucketVars(const ANSICHAR* Rules, FStringView LoginId = TestLoginId)
	{
		FABVars Vars;
		UE::WindowsConfigRules::Private::AddABBucketVars(RulesView(Rules), LoginId, Vars);
		return Vars;
	}

	static FABVars ParseRules(const ANSICHAR* Rules, FABVars Predefined)
	{
		return FGenericConfigRules::ParseConfigRules(RulesView(Rules), MoveTemp(Predefined));
	}

	// Returns the value of Key, or "<unset>" so a missing key shows up clearly in a failed comparison
	static FString GetVar(const FABVars& Vars, const TCHAR* Key)
	{
		const FString* Found = Vars.Find(Key);
		return Found ? *Found : FString(TEXT("<unset>"));
	}

	static int32 NumABBucketVars(const FABVars& Vars)
	{
		int32 Num = 0;
		for (const TPair<FString, FString>& Var : Vars)
		{
			Num += Var.Key.StartsWith(TEXT("SRC_ABBucket_")) ? 1 : 0;
		}
		return Num;
	}

	// The compiler's output for one experiment at 5%: buckets [0, 500) are test and [5000, 5500) are control
	const ANSICHAR* const GeneratedBlock =
		"// BEGIN GENERATED EXPERIMENTS (do not edit)\n"
		"// experiment: d3d12_residency JIRA-123\n"
		"if:((SourceType=SRC_ABBucket_d3d12_residency,CompareType=CMP_Less,MatchString=\"500\"))\n"
		"set:(ABCohort_d3d12_residency=test,WindowsCompat.r.D3D12.Residency=1)\n"
		"elseif:((SourceType=SRC_ABBucket_d3d12_residency,CompareType=CMP_GreaterEqual,MatchString=\"5000\"),(SourceType=SRC_ABBucket_d3d12_residency,CompareType=CMP_Less,MatchString=\"5500\"))\n"
		"set:(ABCohort_d3d12_residency=control)\n"
		"endif:\n"
		"// END GENERATED EXPERIMENTS\n";
}

using namespace UE::WindowsConfigRulesTest::Private;

TEST_CASE_NAMED(FWindowsConfigRulesABGoldenVectorsTest, "System::ApplicationCore::ConfigRules::ABBucket::GoldenVectors", "[ApplicationContextMask][SmokeFilter]")
{
	for (const FGoldenVector& Vector : GoldenVectors)
	{
		const FTCHARToUTF8 Rules(Vector.Token);
		FABVars Vars;
		UE::WindowsConfigRules::Private::AddABBucketVars(TConstArrayView<uint8>(reinterpret_cast<const uint8*>(Rules.Get()), Rules.Length()), Vector.LoginId, Vars);
		CHECK_EQUALS_SENSITIVE(*FString::Printf(TEXT("%s with LoginId %s"), Vector.Token, Vector.LoginId), GetVar(Vars, Vector.Token), FString::FromInt(Vector.Bucket));
	}
}

TEST_CASE_NAMED(FWindowsConfigRulesABUnsetTest, "System::ApplicationCore::ConfigRules::ABBucket::UnsetWithoutLoginId", "[ApplicationContextMask][SmokeFilter]")
{
	CHECK_EQUALS(TEXT("An empty LoginId adds no bucket"), BucketVars("SRC_ABBucket_foo", TEXT("")).Num(), 0);
}

TEST_CASE_NAMED(FWindowsConfigRulesABScanTest, "System::ApplicationCore::ConfigRules::ABBucket::Scan", "[ApplicationContextMask][SmokeFilter]")
{
	{
		const FABVars Vars = BucketVars("if:((SourceType=SRC_ABBucket_Foo,CompareType=CMP_Less,MatchString=\"1\"))\nset:(x=$(src_abbucket_FOO))\n");
		CHECK_EQUALS(TEXT("Names that differ only in case share one bucket"), NumABBucketVars(Vars), 1);
		CHECK_EQUALS_SENSITIVE(TEXT("The shared bucket uses the lowercased salt"), GetVar(Vars, TEXT("SRC_ABBucket_foo")), FString(TEXT("6551")));
	}
	{
		const FABVars Vars = BucketVars("set:(x=1)\nif:((SourceType=SRC_ABBucket_foo");
		CHECK_EQUALS_SENSITIVE(TEXT("A name at the end of the file, with no trailing newline"), GetVar(Vars, TEXT("SRC_ABBucket_foo")), FString(TEXT("6551")));
	}
	{
		const FABVars Vars = BucketVars("// experiment on SRC_ABBucket_foo\n");
		CHECK_EQUALS_SENSITIVE(TEXT("A name inside a comment still gets a bucket"), GetVar(Vars, TEXT("SRC_ABBucket_foo")), FString(TEXT("6551")));
	}
	{
		const FABVars Vars = BucketVars("(SourceType=SRC_ABBucket_foo_bar),(SourceType=SRC_ABBucket_foo)");
		CHECK_EQUALS(TEXT("A name that extends another is a separate experiment"), NumABBucketVars(Vars), 2);
		CHECK_EQUALS_SENSITIVE(TEXT("foo has its own bucket"), GetVar(Vars, TEXT("SRC_ABBucket_foo")), FString(TEXT("6551")));
		CHECK_EQUALS_SENSITIVE(TEXT("foo_bar has its own bucket"), GetVar(Vars, TEXT("SRC_ABBucket_foo_bar")), FString(TEXT("2426")));
	}
	{
		const ANSICHAR* Rules =
			"if:((SourceType=SRC_ABBucket_rhi-toggle.v2,CompareType=CMP_GreaterEqual,MatchString=\"0\"))\n"
			"set:(Assigned=1)\n"
			"endif:\n"
			"condition:((SourceType=[EXIST],CompareType=CMP_Exist,MatchString=\"SRC_ABBucket_rhi-toggle.v2\")),(Exists=1)";
		const FABVars Buckets = BucketVars(Rules);
		CHECK_EQUALS(TEXT("A name with punctuation is one experiment"), NumABBucketVars(Buckets), 1);
		CHECK_MESSAGE(TEXT("A name with punctuation is registered whole"), Buckets.Contains(TEXT("SRC_ABBucket_rhi-toggle.v2")));
		const FABVars Vars = ParseRules(Rules, Buckets);
		CHECK_EQUALS_SENSITIVE(TEXT("A condition on a name with punctuation evaluates"), GetVar(Vars, TEXT("Assigned")), FString(TEXT("1")));
		CHECK_EQUALS_SENSITIVE(TEXT("[EXIST] finds a name with punctuation"), GetVar(Vars, TEXT("Exists")), FString(TEXT("1")));
	}
	CHECK_EQUALS(TEXT("The prefix must start a name and be followed by one"), BucketVars("XSRC_ABBucket_foo SRC_ABBucket_ (SRC_ABBucket_)").Num(), 0);
	CHECK_EQUALS(TEXT("A name with non-ASCII characters is left unset"), BucketVars("(SourceType=SRC_ABBucket_caf\xC3\xA9)").Num(), 0);
}

TEST_CASE_NAMED(FWindowsConfigRulesABExpandTest, "System::ApplicationCore::ConfigRules::ABBucket::ExpandVariable", "[ApplicationContextMask][SmokeFilter]")
{
	const ANSICHAR* Rules = "set:(Debug=bucket $(SRC_ABBucket_foo))\n";
	const FABVars Vars = ParseRules(Rules, BucketVars(Rules));
	CHECK_EQUALS_SENSITIVE(TEXT("$() expands to the bucket"), GetVar(Vars, TEXT("Debug")), FString(TEXT("bucket 6551")));

	const ANSICHAR* NestedRules = "set:(Debug=\"SRC_ABBucket_label/$(SRC_ABBucket_foo)\")\n";
	const FABVars NestedBuckets = BucketVars(NestedRules);
	CHECK_EQUALS_SENSITIVE(TEXT("A reference inside another name still gets a bucket"), GetVar(NestedBuckets, TEXT("SRC_ABBucket_foo")), FString(TEXT("6551")));
	CHECK_EQUALS(TEXT("The name containing the reference gets no bucket"), NumABBucketVars(NestedBuckets), 1);
	CHECK_MESSAGE(TEXT("A reference inside another name expands"), GetVar(ParseRules(NestedRules, NestedBuckets), TEXT("Debug")).Contains(TEXT("label/6551")));
}

TEST_CASE_NAMED(FWindowsConfigRulesABRangesTest, "System::ApplicationCore::ConfigRules::ABBucket::RangeBoundaries", "[ApplicationContextMask][SmokeFilter]")
{
	struct FCase
	{
		int32 Bucket;
		const TCHAR* ExpectedCohorts;
		const TCHAR* ExpectedCVar;
	};
	const FCase Cases[] =
	{
		{ 0, TEXT("d3d12_residency=test"), TEXT("1") },
		{ 499, TEXT("d3d12_residency=test"), TEXT("1") },
		{ 500, TEXT(""), TEXT("<unset>") },
		{ 4999, TEXT(""), TEXT("<unset>") },
		{ 5000, TEXT("d3d12_residency=control"), TEXT("<unset>") },
		{ 5499, TEXT("d3d12_residency=control"), TEXT("<unset>") },
		{ 5500, TEXT(""), TEXT("<unset>") },
		{ 9999, TEXT(""), TEXT("<unset>") },
	};

	for (const FCase& Case : Cases)
	{
		const FABVars Vars = ParseRules(GeneratedBlock, FABVars{ { TEXT("SRC_ABBucket_d3d12_residency"), FString::FromInt(Case.Bucket) } });
		CHECK_EQUALS_SENSITIVE(*FString::Printf(TEXT("Cohorts at bucket %d"), Case.Bucket), FGenericConfigRules::FormatCohorts(Vars), FString(Case.ExpectedCohorts));
		CHECK_EQUALS_SENSITIVE(*FString::Printf(TEXT("CVar at bucket %d"), Case.Bucket), GetVar(Vars, TEXT("WindowsCompat.r.D3D12.Residency")), FString(Case.ExpectedCVar));
	}
}

TEST_CASE_NAMED(FWindowsConfigRulesABOldClientTest, "System::ApplicationCore::ConfigRules::ABBucket::OldClient", "[ApplicationContextMask][SmokeFilter]")
{
	// Old clients never define SRC_ABBucket_*, so every experiment condition is false
	const FABVars Vars = ParseRules(GeneratedBlock, FABVars{ { TEXT("SRC_DeviceBucket"), TEXT("0") } });
	for (const TPair<FString, FString>& Var : Vars)
	{
		CHECK_FALSE_MESSAGE(*FString::Printf(TEXT("Old client sets no cohort (%s)"), *Var.Key), Var.Key.StartsWith(TEXT("ABCohort_")));
		CHECK_FALSE_MESSAGE(*FString::Printf(TEXT("Old client sets no CVar (%s)"), *Var.Key), Var.Key.StartsWith(TEXT("WindowsCompat.")));
	}
}

#endif // WITH_TESTS
