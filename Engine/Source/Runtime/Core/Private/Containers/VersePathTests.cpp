// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.
 
#if WITH_TESTS
 
#include "Containers/Map.h"
#include "Containers/Set.h"
#include "Containers/VersePath.h"
#include "Tests/TestHarnessAdapter.h"
 
TEST_CASE_NAMED(FVersePath_BasicEqualityHash, "System::Core::Containers::VersePath.BasicEqualityHash",
	"[Core][Containers][VersePath][SmokeFilter]")
{
	using UE::Core::FVersePath;

	FVersePath A, B;

	// Domain case-insensitive, subpath case-sensitive
	CHECK(FVersePath::TryMake(A, TEXT("/User@Domain.com/Namespace/Project")));
	CHECK(FVersePath::TryMake(B, TEXT("/user@domain.com/Namespace/Project")));
	CHECK(A == B);
	CHECK(A.Compare(B) == 0);
	CHECK(GetTypeHash(A) == GetTypeHash(B));
	// The hash is that of the path with its domain lowercased
	CHECK(GetTypeHash(A) == FCrc::StrCrc32(TEXT("/user@domain.com/Namespace/Project")));

	// Also for a domain longer than the chunks GetTypeHash lowercases it in
	const FString LongLabel = FString::ChrN(50, TEXT('L'));
	const FString LongDomainPath = FString::Printf(TEXT("/User@%s.%s.Domain.com/Namespace/Project"), *LongLabel, *LongLabel);
	CHECK(FVersePath::TryMake(A, LongDomainPath));
	const FString LowerDomainPath = FVersePath::MakeKeyString(LongDomainPath);
	CHECK(FVersePath::TryMake(B, LowerDomainPath));
	CHECK(A == B);
	CHECK(GetTypeHash(A) == GetTypeHash(B));
	CHECK(GetTypeHash(A) == FCrc::StrCrc32(*LowerDomainPath));

	CHECK(FVersePath::TryMake(A, TEXT("/User@Domain.com/Namespace/Project")));
	CHECK(FVersePath::TryMake(B, TEXT("/USER@DOMAIN.COM/Namespace/project")));
	CHECK(A != B);
	CHECK(GetTypeHash(A) != GetTypeHash(B));

	CHECK(FVersePath::TryMake(A, TEXT("/user@domain.com/Namespace/Project")));
	CHECK(FVersePath::TryMake(B, TEXT("/user@domain.com/Namespace/project"))); // subpath differs by case
	CHECK(A != B);
	CHECK(GetTypeHash(A) != GetTypeHash(B));

	CHECK(UE::Core::FVersePath::TryMake(A, TEXT("/user@domain.com")));
	CHECK(UE::Core::FVersePath::TryMake(B, TEXT("/user@domain.com")));
	CHECK(A == B);
	CHECK(GetTypeHash(A) == GetTypeHash(B));

	CHECK(UE::Core::FVersePath::TryMake(A, TEXT("/user@domain.com")));
	CHECK(UE::Core::FVersePath::TryMake(B, TEXT("/User@Domain.com")));
	CHECK(A == B);
	CHECK(GetTypeHash(A) == GetTypeHash(B));

	CHECK(UE::Core::FVersePath::TryMake(A, TEXT("/user1@domain.com")));
	CHECK(UE::Core::FVersePath::TryMake(B, TEXT("/user2@verse.org")));
	CHECK(A != B);
	CHECK(GetTypeHash(A) != GetTypeHash(B));

	CHECK(UE::Core::FVersePath::TryMake(A, TEXT("/user1@domain.com/Project")));
	CHECK(UE::Core::FVersePath::TryMake(B, TEXT("/user2@verse.org/Project")));
	CHECK(A != B);
	CHECK(GetTypeHash(A) != GetTypeHash(B));
}

TEST_CASE_NAMED(FVersePath_IsBaseOf, "System::Core::Containers::VersePath.IsBaseOf",
	"[Core][Containers][VersePath][SmokeFilter]")
{
	using UE::Core::FVersePath;

	FVersePath Base, Equal, Child, Sibling, OtherDomain;
	REQUIRE(FVersePath::TryMake(Base, TEXT("/user@domain.com/path1")));
	REQUIRE(FVersePath::TryMake(Equal, TEXT("/user@domain.com/path1")));
	REQUIRE(FVersePath::TryMake(Child, TEXT("/user@domain.com/path1/path2/leaf")));
	REQUIRE(FVersePath::TryMake(Sibling, TEXT("/user@domain.com/path2/leaf")));
	REQUIRE(FVersePath::TryMake(OtherDomain, TEXT("/user@other.com/path1/leaf")));

	FStringView Leaf;
	CHECK(Base.IsBaseOf(Equal, &Leaf));
	CHECK(Leaf.IsEmpty());

	CHECK(Base.IsBaseOf(Child, &Leaf));
	CHECK(Leaf == FStringView(TEXT("path2/leaf")));

	CHECK_FALSE(Base.IsBaseOf(Sibling, &Leaf));
	CHECK(Leaf.IsEmpty());

	CHECK_FALSE(Base.IsBaseOf(OtherDomain, &Leaf));
	CHECK(Leaf.IsEmpty());

	// Domain case-insensitive, subpath case-sensitive
	FVersePath MixedCaseChild, SubpathCaseChild, DomainOnly, LongerDomainChild;
	REQUIRE(FVersePath::TryMake(MixedCaseChild, TEXT("/User@Domain.com/path1/Leaf")));
	REQUIRE(FVersePath::TryMake(SubpathCaseChild, TEXT("/user@domain.com/Path1/leaf")));
	REQUIRE(FVersePath::TryMake(DomainOnly, TEXT("/USER@domain.com")));
	REQUIRE(FVersePath::TryMake(LongerDomainChild, TEXT("/user@domain.community/path1")));

	CHECK(Base.IsBaseOf(MixedCaseChild, &Leaf));
	CHECK(Leaf.Equals(TEXTVIEW("Leaf"), ESearchCase::CaseSensitive));

	CHECK(MixedCaseChild.IsBaseOf(MixedCaseChild, &Leaf));
	CHECK(Leaf.IsEmpty());

	CHECK_FALSE(Base.IsBaseOf(SubpathCaseChild, &Leaf));
	CHECK(Leaf.IsEmpty());

	CHECK(DomainOnly.IsBaseOf(MixedCaseChild, &Leaf));
	CHECK(Leaf.Equals(TEXTVIEW("path1/Leaf"), ESearchCase::CaseSensitive));

	CHECK_FALSE(DomainOnly.IsBaseOf(LongerDomainChild, &Leaf));
	CHECK(Leaf.IsEmpty());
}

TEST_CASE_NAMED(FVersePath_MakeKeyString, "System::Core::Containers::VersePath.MakeKeyString",
	"[Core][Containers][VersePath][SmokeFilter]")
{
	using UE::Core::FVersePath;

	CHECK(FVersePath::MakeKeyString(TEXTVIEW("/User@Domain.com/Foo/Bar")).Equals(TEXT("/user@domain.com/Foo/Bar"), ESearchCase::CaseSensitive));
	CHECK(FVersePath::MakeKeyString(TEXTVIEW("/Verse.org")).Equals(TEXT("/verse.org"), ESearchCase::CaseSensitive));
	// Not checked against the grammar
	CHECK(FVersePath::MakeKeyString(TEXTVIEW("/Domain.com/Class.Field")).Equals(TEXT("/domain.com/Class.Field"), ESearchCase::CaseSensitive));
	CHECK(FVersePath::MakeKeyString(TEXTVIEW("Domain.com/Foo")).Equals(TEXT("Domain.com/Foo"), ESearchCase::CaseSensitive));
	CHECK(FVersePath::MakeKeyString(TEXTVIEW("")).IsEmpty());
	CHECK(FVersePath::MakeKeyString(TEXTVIEW("/")).Equals(TEXT("/"), ESearchCase::CaseSensitive));
}

TEST_CASE_NAMED(FVersePath_Compare, "System::Core::Containers::VersePath.Compare",
	"[Core][Containers][VersePath][SmokeFilter]")
{
	using UE::Core::FVersePath;

	auto Make = [](const TCHAR* Path)
	{
		FVersePath Result;
		CHECK(FVersePath::TryMake(Result, Path));
		return Result;
	};

	// Orders as the paths would with their domains lowercased
	CHECK(Make(TEXT("/B.com/X")).Compare(Make(TEXT("/a.com/X"))) > 0);
	CHECK(Make(TEXT("/a.com/X")).Compare(Make(TEXT("/B.com/X"))) < 0);
	CHECK(Make(TEXT("/Verse.org/a")).Compare(Make(TEXT("/verse.org/B"))) > 0);
	CHECK(Make(TEXT("/Verse.org")).Compare(Make(TEXT("/verse.org/A"))) < 0);
	CHECK(Make(TEXT("/verse.org/A")).Compare(Make(TEXT("/VERSE.ORG"))) > 0);
	CHECK(Make(TEXT("/ab/X")).Compare(Make(TEXT("/AB.c/X"))) > 0);
	CHECK(Make(TEXT("/Verse.org/A")).Compare(Make(TEXT("/verse.org/A"))) == 0);
}

TEST_CASE_NAMED(FVersePath_NativeContainers, "System::Core::Containers::VersePath.NativeContainers",
	"[Core][Containers][VersePath][SmokeFilter]")
{
	using UE::Core::FVersePath;

	// Containers use operator== and GetTypeHash, so Verse paths differing only in the case of their Verse domain are one
	// element or key, while a case difference in the rest of the path keeps them apart. Reflected containers compare
	// through operator== as well.
	FVersePath Lower, Upper, OtherSubpathCase;
	REQUIRE(FVersePath::TryMake(Lower, TEXT("/user@domain.com/Module")));
	REQUIRE(FVersePath::TryMake(Upper, TEXT("/User@Domain.com/Module")));
	REQUIRE(FVersePath::TryMake(OtherSubpathCase, TEXT("/user@domain.com/module")));

	const TArray<FVersePath> Array = { Lower };
	CHECK(Array.Contains(Upper));
	CHECK_FALSE(Array.Contains(OtherSubpathCase));

	// Adding an element equal to one already in the set replaces it, so the set keeps the last spelling added
	TSet<FVersePath> Set;
	Set.Add(Lower);
	Set.Add(Upper);
	CHECK(Set.Num() == 1);
	CHECK(Set.Contains(Lower));
	CHECK(Set.Array()[0].ToString().Equals(TEXT("/User@Domain.com/Module"), ESearchCase::CaseSensitive));
	Set.Add(OtherSubpathCase);
	CHECK(Set.Num() == 2);

	TMap<FVersePath, int32> Map;
	Map.Add(Lower, 1);
	const int32* Found = Map.Find(Upper);
	CHECK((Found != nullptr && *Found == 1));
	Map.Add(Upper, 2);
	CHECK(Map.Num() == 1);
	CHECK(Map.FindRef(Lower) == 2);
	CHECK_FALSE(Map.Contains(OtherSubpathCase));
}

TEST_CASE_NAMED(FVersePath_Accessors, "System::Core::Containers::VersePath.Accessors",
	"[Core][Containers][VersePath][SmokeFilter]")
{
	using UE::Core::FVersePath;

	FVersePath P;
	REQUIRE(FVersePath::TryMake(P, TEXT("/User@Domain.com/Foo/Bar")));

	// The domain keeps its case, except in the key string
	CHECK(P.ToString().Equals(FString(TEXT("/User@Domain.com/Foo/Bar")), ESearchCase::CaseSensitive));
	CHECK(P.ToKeyString().Equals(FString(TEXT("/user@domain.com/Foo/Bar")), ESearchCase::CaseSensitive));
	CHECK(P.GetVerseDomain().Equals(FString(TEXT("User@Domain.com")), ESearchCase::CaseSensitive));
	CHECK(P.GetVerseDomainAsStringView().Equals(TEXTVIEW("User@Domain.com"), ESearchCase::CaseSensitive));
	CHECK(P.GetPathExceptVerseDomain().Equals(FString(TEXT("/Foo/Bar")), ESearchCase::CaseSensitive));

	// A domain may start with "Classes_", which mount point names strip
	FVersePath ClassesPrefixed;
	REQUIRE(FVersePath::TryMake(ClassesPrefixed, TEXT("/Classes_User@Domain.com/Foo")));
	CHECK(ClassesPrefixed.GetVerseDomain().Equals(FString(TEXT("Classes_User@Domain.com")), ESearchCase::CaseSensitive));
	CHECK(ClassesPrefixed.GetVerseDomainAsStringView().Equals(TEXTVIEW("Classes_User@Domain.com"), ESearchCase::CaseSensitive));
	CHECK(ClassesPrefixed.GetPathExceptVerseDomain().Equals(FString(TEXT("/Foo")), ESearchCase::CaseSensitive));

	// A Verse path that holds no path has no domain
	FVersePath Empty;
	CHECK(Empty.GetVerseDomainAsStringView().IsEmpty());
	CHECK(Empty.GetPathExceptVerseDomain().IsEmpty());
}

TEST_CASE_NAMED(FVersePath_Validation_FullPath, "System::Core::Containers::VersePath.Validation.FullPath",
	"[Core][Containers][VersePath][SmokeFilter]")
{
	using UE::Core::FVersePath;

	auto ExpectInvalid = [](const TCHAR* S, const TCHAR* Contains = nullptr)
	{
		FText Err;
		bool bOk = FVersePath::TryMake(*new UE::Core::FVersePath(), S, &Err);
		CHECK_FALSE(bOk);
		CHECK(!Err.IsEmpty());
		if (Contains)
		{
			CHECK(Err.BuildSourceString().Contains(Contains));
		}
	};

	auto ExpectValid = [](const TCHAR* S)
	{
		FText Err;
		UE::Core::FVersePath P;
		CHECK(FVersePath::TryMake(P, S, &Err));
		CHECK(Err.IsEmpty());
	};

	// Must start with '/'
	ExpectInvalid(TEXT("user@domain.com/Foo"), TEXT("must start with a slash"));

	// Empty domain
	ExpectInvalid(TEXT("/"), TEXT("Verse domain cannot be empty"));

	// Domain label: cannot start with '-' or '.'
	ExpectInvalid(TEXT("/-domain/Foo"), TEXT("cannot start with a dash"));
	ExpectInvalid(TEXT("/.domain/Foo"), TEXT("cannot start with a dot"));

	// Invalid chars in domain label; whitespace forbidden
	ExpectInvalid(TEXT("/dom ain/Foo"), TEXT("whitespace"));
	ExpectInvalid(TEXT("/do^main/Foo"), TEXT("cannot contain"));

	// '@' form: label@label is allowed; missing rhs label is invalid
	ExpectValid(TEXT("/domain.com"));
	ExpectValid(TEXT("/user@domain.com"));
	ExpectValid(TEXT("/user@domain.com/Foo"));
	ExpectInvalid(TEXT("/@domain.com"), TEXT(""));
	ExpectInvalid(TEXT("/user@"), TEXT("Invalid Verse domain"));

	// Subpath rules
	ExpectValid(TEXT("/domain/Foo"));
	ExpectValid(TEXT("/domain/_Foo0/Bar1")); // underscores and digits after first char OK
	ExpectInvalid(TEXT("/domain//Foo"), TEXT("cannot have consecutive slashes"));
	ExpectInvalid(TEXT("/domain/Foo/"), TEXT("cannot end with a slash"));

	// Ident rules: first char must be alpha or '_'; no hyphens or spaces
	ExpectInvalid(TEXT("/domain/1abc"), TEXT("cannot start with a number"));
	ExpectInvalid(TEXT("/domain/ab-c"), TEXT("cannot contain"));
	ExpectInvalid(TEXT("/domain/a b"), TEXT("cannot contain"));
}

TEST_CASE_NAMED(FVersePath_Validation_Helpers, "System::Core::Containers::VersePath.Validation.Helpers",
	"[Core][Containers][VersePath][SmokeFilter]")
{
	using UE::Core::FVersePath;

	// IsValidDomain (null-terminated)
	{
		FText Err;
		CHECK(FVersePath::IsValidDomain(TEXT("user@domain.com"), &Err));
		CHECK(Err.IsEmpty());

		CHECK_FALSE(FVersePath::IsValidDomain(TEXT("-bad"), &Err));
		CHECK(!Err.IsEmpty());
	}

	// IsValidDomain (bounded length)
	{
		const TCHAR* S = TEXT("user@domain.com@@@@"); // only first part should be considered by len
		FText Err;
		CHECK(FVersePath::IsValidDomain(S, 15, &Err)); // "user@domain.com" length
		CHECK(Err.IsEmpty());

		CHECK_FALSE(FVersePath::IsValidDomain(S, 0, &Err)); // empty
	}

	// IsValidSubpath
	{
		FText Err;
		CHECK(FVersePath::IsValidSubpath(TEXT("Foo/Bar"), &Err));
		CHECK(Err.IsEmpty());

		CHECK_FALSE(FVersePath::IsValidSubpath(TEXT(""), &Err)); // empty
		CHECK_FALSE(FVersePath::IsValidSubpath(TEXT("Foo/"), &Err)); // ends with slash
		CHECK_FALSE(FVersePath::IsValidSubpath(TEXT("Foo//Bar"), &Err)); // consecutive slashes
	}

	// IsValidIdent
	{
		FText Err;
		CHECK(FVersePath::IsValidIdent(TEXT("_Good1"), &Err));
		CHECK(Err.IsEmpty());

		CHECK_FALSE(FVersePath::IsValidIdent(TEXT("1Bad"), &Err));
		CHECK_FALSE(FVersePath::IsValidIdent(TEXT("Bad-Char"), &Err));
		CHECK_FALSE(FVersePath::IsValidIdent(TEXT("_"), &Err)); // lone underscore is reserved
		CHECK_FALSE(Err.IsEmpty());

		// Both overloads clear a previous error on success
		CHECK(FVersePath::IsValidIdent(TEXT("Good"), &Err));
		CHECK(Err.IsEmpty());
		CHECK_FALSE(FVersePath::IsValidIdent(TEXT("Bad-Char"), &Err));
		CHECK(FVersePath::IsValidIdent(TEXT("GoodXYZ"), 4, &Err));
		CHECK(Err.IsEmpty());
	}
}

TEST_CASE_NAMED(FVersePath_IsValidVerseIdentifier, "System::Core::Containers::VersePath.IsValidVerseIdentifier",
	"[Core][Containers][VersePath][SmokeFilter]")
{
	using namespace UE::Core;

	const TCHAR* ValidIdents[] = { TEXT("a"), TEXT("Z"), TEXT("_a"), TEXT("A1_b"), TEXT("__x"), TEXT("a_"), TEXT("MyEntity2") };
	for (const TCHAR* Ident : ValidIdents)
	{
		FText Err = FText::FromString(TEXT("stale"));
		CHECK(IsValidVerseIdentifier(Ident, &Err));
		CHECK(Err.IsEmpty());
	}

	const TCHAR* InvalidIdents[] =
	{
		TEXT(""),			// empty
		TEXT("_"),			// reserved
		TEXT("1a"),			// leading digit
		TEXT("a-b"),
		TEXT("a b"),
		TEXT(" a"),
		TEXT("a:b"),
		TEXT("a+b"),
		TEXT("a.b"),
		TEXT("a/b"),
		TEXT("a,b"),
		TEXT("caf\u00E9"),	// non-ASCII letter
		TEXT("\u58C11"),	// non-ASCII start
	};
	for (const TCHAR* Ident : InvalidIdents)
	{
		FText Err;
		CHECK_FALSE(IsValidVerseIdentifier(Ident, &Err));
		CHECK_FALSE(Err.IsEmpty());
	}

	// The term replacement is used in the message
	{
		FText Err;
		const FText Term = FText::FromString(TEXT("Entity name"));
		CHECK_FALSE(IsValidVerseIdentifier(TEXT("1a"), &Err, &Term));
		CHECK(Err.ToString().Contains(TEXT("Entity name")));
		CHECK_FALSE(IsValidVerseIdentifier(TEXT("_"), &Err, &Term));
		CHECK(Err.ToString().Contains(TEXT("Entity name")));
	}

	// A view into a larger string only validates the view
	{
		const FStringView View = FStringView(TEXT("Good-Bad")).Left(4);
		CHECK(IsValidVerseIdentifier(View));
	}
}

TEST_CASE_NAMED(FVersePath_IdentifierUtils, "System::Core::Containers::VersePath.IdentifierUtils",
	"[Core][Containers][VersePath][SmokeFilter]")
{
	using namespace UE::Core;

	// Leading digit -> prefixed underscore; hyphens removed
	CHECK(MakeValidVerseIdentifier(TEXT("1234-5678")) == FString(TEXT("_12345678")));
	// whitespace -> single underscores (trim trailing)
	CHECK(MakeValidVerseIdentifier(TEXT("  foo   bar  ")) == FString(TEXT("foo_bar")));
	// nothing legal left -> fallback, never the reserved lone underscore
	CHECK(MakeValidVerseIdentifier(TEXT("!!!")) == FString(TEXT("_0")));
	CHECK(MakeValidVerseIdentifier(TEXT("_")) == FString(TEXT("_0")));
	CHECK(MakeValidVerseIdentifier(TEXT("")) == FString(TEXT("_0")));
	CHECK(MakeValidVerseIdentifier(TEXT("!!!"), TEXT("Entity")) == FString(TEXT("Entity")));
	// trailing underscore is trimmed
	CHECK(MakeValidVerseIdentifier(TEXT("abc ")) == FString(TEXT("abc")));
	CHECK(MakeValidVerseIdentifier(TEXT("550e8400-e29b-41d4-a716-446655440000")) ==
		FString(TEXT("_550e8400e29b41d4a716446655440000")));

	// Legal identifiers come back unchanged
	const TCHAR* ValidIdents[] = { TEXT("a"), TEXT("_a"), TEXT("A1_b"), TEXT("__x"), TEXT("a_"), TEXT("Entity_abc123xyz") };
	for (const TCHAR* Ident : ValidIdents)
	{
		CHECK(MakeValidVerseIdentifier(Ident) == FString(Ident));
	}

	// Any input produces a legal identifier
	const TCHAR* AnyInputs[] =
	{
		TEXT(""), TEXT("-"), TEXT("_"), TEXT(" _ "), TEXT("  "), TEXT("1"), TEXT("!!!"),
		TEXT("\u58C1"), TEXT("\u58C11"), TEXT("caf\u00E9"), TEXT("My:Entity+1"), TEXT("SM-Rock 01"),
	};
	for (const TCHAR* Input : AnyInputs)
	{
		const FString Ident = MakeValidVerseIdentifier(Input);
		CHECK(IsValidVerseIdentifier(Ident));
	}
}

#endif // WITH_TESTS
