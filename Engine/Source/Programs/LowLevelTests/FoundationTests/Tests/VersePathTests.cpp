// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Misc/VersePath.h"
#include "Misc/VersePathBlob.h"

#include "TestCommon/Expectations.h"
#include "TestHarness.h"

class FVersePathTestsBase
{
public:
	void RunBasicTests();
	void RunBlobTests();
	void Run2BlobTests();

private:
	struct FAllReferences
	{
		~FAllReferences()
		{
			for (UE::Core::FWeakVersePath H : Set)
			{
				TestEqual(TEXT("Unref'ed paths should be cleaned up, except '/'"), (H == UE::Core::GlobalVersePathRootHandle), !!UE::Core::FStrongVersePath(H));
			}
		}
		void Add(UE::Core::FWeakVersePath H)
		{
			if (H)
			{
				Add(H.GetParent());
				Add(H.GetNested());
				Set.Add(H);
			}
		}
		template<typename... Ts UE_REQUIRES(TIsConstructible<UE::Core::FStrongVersePath, Ts...>::Value)>
		UE::Core::FStrongVersePath Make(Ts&&... Args)
		{
			UE::Core::FStrongVersePath Path { Forward<Ts>(Args)... };
			Add(Path);
			return Path;
		}
		TSet<UE::Core::FWeakVersePath> Set;
	};
};

void FVersePathTestsBase::RunBasicTests()
{
	using namespace UE::Core;

	const FUtf8StringView TestPaths[] =
	{
		u8R"(/)",
		u8R"(/user@example.com/A/B/C)",
		u8R"(/user@example.com/A/C)",
		u8R"(/user@example.com/B/C)",
		u8R"(/epiclabs@fortnite.com/A/B)",
		u8R"(/verse.org/operator'+')",
		u8R"(/example/A/(/example/A/B:)C)",
	};
	constexpr unsigned ArraySize = UE_ARRAY_COUNT(TestPaths);

	FAllReferences AllRefs;
	FStrongVersePath Handles[ArraySize];
	for (unsigned i = 0; i < ArraySize; ++i)
	{
		Handles[i] = AllRefs.Make(TestPaths[i]);
		// Note: this equivalence does not hold generally, only for paths that are already canonicalized, which all the paths in the array as
		// committed are. At time of this writing, this means the top-level element must be all lowercase.
		TestEqualSensitive(TEXT("Test paths should be reconstructible"), Handles[i].ToString(), TestPaths[i]);
	}

	TestTrue(TEXT(R"(Root path "/" should map to GlobalVersePathRootHandle)"), Handles[0] == GlobalVersePathRootHandle);
	TestFalse(TEXT(""), Handles[1].GetParent() == Handles[2]);
	TestTrue(TEXT(""), Handles[1].GetParent().GetParent() == Handles[2].GetParent());

	TestTrue(TEXT(R"(Root path "/" is not a valid reference path)"), !AllRefs.Make(u8R"(/example/(/:)A)"));
	TestTrue(TEXT("Top-level elements can't have reference paths"), !AllRefs.Make(GlobalVersePathRootHandle, Handles[1], u8"A"));
	TestTrue(TEXT(R"(Reference path can't be "/")"), !AllRefs.Make(Handles[1], GlobalVersePathRootHandle, u8"A"));
	TestTrue(TEXT(R"(Top-level identifier can't start with ".")"), !AllRefs.Make(GlobalVersePathRootHandle, InvalidVersePathHandle, u8".com"));
	TestTrue(TEXT(R"(Top-level identifier can't start with ".")"), !AllRefs.Make(u8"/.com"));
	TestTrue(TEXT(R"(Non top-level identifier can't contain ".")"), !AllRefs.Make(Handles[1], InvalidVersePathHandle, u8"verse.org"));
	TestTrue(TEXT(R"(Non top-level identifier can't contain ".")"), !AllRefs.Make(u8"/a/verse.org"));
	TestTrue(TEXT("Top-level path constructor should succeed"), !!AllRefs.Make(GlobalVersePathRootHandle, InvalidVersePathHandle, u8"verse.org"));
	TestTrue(TEXT("Non top-level path constructor should succeed"), !!AllRefs.Make(Handles[1], InvalidVersePathHandle, u8"D"));
	TestTrue(TEXT("Non top-level path constructor with reference path should succeed"), !!AllRefs.Make(Handles[1], Handles[2], u8"D"));
	TestTrue(TEXT("Very deep path constructor should succeed"), !!AllRefs.Make(u8R"(/a/v/e/r/y/d/e/e/p/p/a/t/h)"));
	TestTrue(TEXT("Top-level identifier should be case-insensitive"), AllRefs.Make(u8R"(/VERSE.ORG)") == AllRefs.Make(u8R"(/verse.org)"));
	TestTrue(TEXT("Non top-level path identifier should be case-sensitive"), AllRefs.Make(u8R"(/verse.org/A)") != AllRefs.Make(u8R"(/verse.org/a)"));

	const FUtf8StringView MinimalPaths[] =
	{
		u8R"(/user@example.com/A/B/C)",
		u8R"(/user@example.com/A/C)",
		u8R"(/user@example.com/B/C)",
		u8R"(/epiclabs@fortnite.com/A/B)",
	};
	for (FUtf8StringView Path : MinimalPaths)
	{
		TestTrue(TEXT("Minimal grammar should parse this path"), !!AllRefs.Make(Path, FVersePathGrammar::Minimal));
	}
	const FUtf8StringView NonMinimalPaths[] =
	{
		u8R"(/)",
		u8R"(/verse.org/operator'+')",
		u8R"(/example/A/(/example/A/B:)C)",
	};
	for (FUtf8StringView Path : NonMinimalPaths)
	{
		TestTrue(TEXT("Minimal grammar should not parse this path"), !AllRefs.Make(Path, FVersePathGrammar::Minimal));
	}
	for (unsigned i = 0; i < ArraySize; ++i)
	{
		FStrongVersePath Handle = AllRefs.Make(TestPaths[i], FVersePathGrammar::Minimal);
		TestTrue(TEXT("Minimal grammar should yield either the same handle as Full grammar or no handle"), !Handle || Handle == Handles[i]);
	}

	const FUtf8StringView PermissivePaths[] =
	{
		u8R"(/verse.org/$operator'+')"
	};
	for (FUtf8StringView Path : PermissivePaths)
	{
		TestTrue(TEXT("Minimal grammar should not parse this path"), !AllRefs.Make(Path, FVersePathGrammar::Minimal));
		TestTrue(TEXT("Full grammar should not parse this path"), !AllRefs.Make(Path, FVersePathGrammar::Full));
		TestTrue(TEXT("Permissive grammar should parse this path"), !!AllRefs.Make(Path, FVersePathGrammar::Permissive));
	}
	for (unsigned i = 0; i < ArraySize; ++i)
	{
		TestTrue(TEXT("Permissive grammar should parse anything Full grammar can"), Handles[i] == AllRefs.Make(TestPaths[i], FVersePathGrammar::Permissive));
	}
}

void FVersePathTestsBase::RunBlobTests()
{
	using namespace UE::Core;

	const FUtf8StringView TestPaths[] =
	{
		u8R"(/)",
		u8R"(/user@example.com/A/B/C)",
		u8R"(/user@example.com/A/C)",
		u8R"(/user@example.com/B/C)",
		u8R"(/epiclabs@fortnite.com/A/B)",
		u8R"(/verse.org/operator'+')",
		u8R"(/example/A/(/example/A/B:)C)",
	};
	constexpr unsigned ArraySize = UE_ARRAY_COUNT(TestPaths);

	FVersePathBlob Blob;
	int32 BlobIndex[ArraySize] = {};
	{
		FAllReferences ToolRefs;
		FVersePathBlob::FBuilder Builder;
		for (unsigned i = 0; i < ArraySize; ++i)
		{
			BlobIndex[i] = Builder.Add(ToolRefs.Make(TestPaths[i]));
			TestFalse(TEXT("Test paths should yield valid indices"), BlobIndex[i] < 0);
		}
		Blob = Builder.Build();
	}
	{
		FAllReferences RuntimeRefs;
		TArray<FStrongVersePath> Committed = Blob.Commit();
		for (FWeakVersePath H : Committed)
		{
			RuntimeRefs.Add(H);
		}
		for (unsigned i = 0; i < ArraySize; ++i)
		{
			TestTrue(TEXT("Invariant: Index == Builder.Add(H) --> Index < 0 || Builder.Build().Commit()[Index] == H"),
				BlobIndex[i] < 0 || Committed[BlobIndex[i]] == RuntimeRefs.Make(TestPaths[i]));
		}
	}
}

void FVersePathTestsBase::Run2BlobTests()
{
	using namespace UE::Core;

	const FUtf8StringView APaths[] =
	{
		u8R"(/)",
		u8R"(/user@example.com/A/B/C)",
		u8R"(/user@example.com/A/C)",
		u8R"(/user@example.com/B/C)",
		u8R"(/epiclabs@fortnite.com/A/B)",
		u8R"(/verse.org/operator'+')",
		u8R"(/example/A/(/example/A/B:)C)",
		u8R"(/verse.org/ModuleA)",
		u8R"(/verse.org/ModuleB/SomeOtherSubPath)"
	}, BPaths[] =
	{
		u8R"(/)",
		u8R"(/some/other/path)",
		u8R"(/epiclabs@fortnite.com/A/B)",
		u8R"(/verse.org/operator'+')",
		u8R"(/example/A/(/example/A/B:)C)",
		u8R"(/verse.org/ModuleB)",
		u8R"(/verse.org/ModuleA/NewSubPath)",
	};

	constexpr unsigned ASize = UE_ARRAY_COUNT(APaths), BSize = UE_ARRAY_COUNT(BPaths);
	FVersePathBlob ABlob, BBlob;
	FVersePathBlob::FBuilder Builder;
	int32 ABlobIndex[ASize] = {}, BBlobIndex[BSize] = {};
	{
		FAllReferences AToolRefs;
		for (unsigned i = 0; i < ASize; ++i)
		{
			ABlobIndex[i] = Builder.Add(AToolRefs.Make(APaths[i]));
			TestFalse(TEXT("Test paths should yield valid indices"), ABlobIndex[i] < 0);
		}
		ABlob = Builder.Build();
		Builder.Reset();
	}
	{
		FAllReferences BToolRefs;
		for (unsigned i = 0; i < BSize; ++i)
		{
			BBlobIndex[i] = Builder.Add(BToolRefs.Make(BPaths[i]));
			TestFalse(TEXT("Test paths should yield valid indices"), BBlobIndex[i] < 0);
		}
		BBlob = Builder.Build();
		Builder.Reset();
	}
	{
		FAllReferences ARefs, BRefs;
		TArray<FStrongVersePath> AHandles, BHandles = BBlob.Commit();
		for (FWeakVersePath H : BHandles) BRefs.Add(H);
		for (unsigned i = 0; i < BSize; ++i)
		{
			TestTrue(TEXT("Invariant: Index == Builder.Add(H) --> Index < 0 || Builder.Build().Commit()[Index] == H"),
				BBlobIndex[i] < 0 || BHandles[BBlobIndex[i]] == BRefs.Make(BPaths[i]));
		}
		AHandles = ABlob.Commit();
		for (FWeakVersePath H : AHandles) ARefs.Add(H);
		for (unsigned i = 0; i < ASize; ++i)
		{
			TestTrue(TEXT("Invariant: Index == Builder.Add(H) --> Index < 0 || Builder.Build().Commit()[Index] == H"),
				ABlobIndex[i] < 0 || AHandles[ABlobIndex[i]] == ARefs.Make(APaths[i]));
		}
		for (unsigned i = 0; i < ASize; ++i)
		{
			for (unsigned j = 0; j < BSize; ++j)
			{
				const int32 AIndex = ABlobIndex[i], BIndex = BBlobIndex[j];
				// Case-sensitive comparison is too restrictive in general case but holds for specifically constructed test arrays
				TestEqual(TEXT("Handles to the same path should be equal"), APaths[i].Equals(BPaths[j], ESearchCase::CaseSensitive),
					((AIndex < 0) == (BIndex < 0)) && (AIndex < 0 || BIndex < 0 || AHandles[AIndex] == BHandles[BIndex]));
			}
		}
		AHandles.Empty();
		for (FWeakVersePath H : ARefs.Set)
		{
			TestEqual(TEXT("Paths ref'ed by A and not B should be cleaned up, except '/'"),
				(H == GlobalVersePathRootHandle) || BRefs.Set.Find(H), !!FStrongVersePath(H));
		}
		for (FWeakVersePath H : BRefs.Set)
		{
			TestTrue(TEXT("All B refs should still be live"), !!FStrongVersePath(H));
		}
	}
}

TEST_CASE("VersePath::Basic", "[VersePath]")
{
	FVersePathTestsBase Tests;
	Tests.RunBasicTests();
}

TEST_CASE("VersePath::Blob", "[VersePath]")
{
	FVersePathTestsBase Tests;
	Tests.RunBlobTests();
	Tests.Run2BlobTests();
}
