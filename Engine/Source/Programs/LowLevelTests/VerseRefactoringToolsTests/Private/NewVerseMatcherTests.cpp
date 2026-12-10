// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include <catch2/catch_test_macros.hpp>
#include <catch2/matchers/catch_matchers_vector.hpp>

#include "CoreMinimal.h"
#include "MatcherTestsCommon.h"
#include "TestHarness.h"
#include "uLang/Common/Text/UTF8String.h"
#include "uLang/Common/Containers/Array.h"
#include "AstMatcher.h"

#include <string>

PRAGMA_DISABLE_EXPERIMENTAL_WARNINGS

namespace
{

constexpr const char* MatcherPredicateFixtureSource = R"fixture(
MatcherPredicateModule<public> := module:

    base_class := class:
        Value:float = 0.0

    derived_class_1 := class(base_class):
        DerivedValue:float = 0.0

    holder_class := class:
        Base:base_class = base_class{}
        Derived:derived_class_1 = derived_class_1{}
        Count:int = 0

    MakeBase():base_class =
        return base_class{}

    MakeInt():int =
        return 0

    UseBases():float =
        Local1 := MakeBase()
        Local2 := MakeBase()
        return Local1.Value + Local2.Value
)fixture";

} // namespace

namespace MatcherTests::NewMatcher
{
TEST_CASE_METHOD(CMatcherBaseTest, "NewVerseMatcher::basicClass", "[VerseMatcher]")
{
	using namespace uLang;
	const uLang::CUTF8String MatcherTestsVerseScript = GetResourcePath("testVerseFiles", "matcherTest.verse");

	uLang::TSRef<uLang::CSemanticProgram> Program = uLang::TSRef<uLang::CSemanticProgram>::New();
	uLang::SBuildResults Result = ParseVerseOneFileHelper(MatcherTestsVerseScript, Program);
	REQUIRE_FALSE(Result.HasFailure());


	Matcher::FASTMatcher2 M = Matcher::ClassDefinition();
	Matcher::FMatcherFinder Finder{*Program};
	Finder.Run(M);
	CHECK(Finder.GetMatches().Num() == 3);
	::TArray<CExprClassDefinition*> ClassList = Finder.GetBaseMatchesAs<CExprClassDefinition>();
	CHECK(ClassList.Num() == 3);
	CHECK(ClassList.FindByPredicate([](const CExprClassDefinition* ClassDefinition)-> bool{ return ClassDefinition->_Class.GetName().AsString() == "base_class"; }));
	CHECK(ClassList.FindByPredicate([](const CExprClassDefinition* ClassDefinition)-> bool{ return ClassDefinition->_Class.GetName().AsString() == "derived_class_1"; }));
	CHECK(ClassList.FindByPredicate([](const CExprClassDefinition* ClassDefinition)-> bool{ return ClassDefinition->_Class.GetName().AsString() == "derived_class_2"; }));
}

TEST_CASE_METHOD(CMatcherBaseTest, "NewVerseMatcher::ClassByName", "[VerseMatcher]")
{
	using namespace uLang;
	const uLang::CUTF8String MatcherTestsVerseScript = GetResourcePath("testVerseFiles", "matcherTest.verse");
	
	uLang::TSRef<uLang::CSemanticProgram> Program = uLang::TSRef<uLang::CSemanticProgram>::New();
	uLang::SBuildResults Result = ParseVerseOneFileHelper(MatcherTestsVerseScript, Program);
	REQUIRE_FALSE(Result.HasFailure());

	Matcher::FMatcherFinder Finder{*Program};
	Finder.Run(Matcher::ClassDefinition(Matcher::HasName("base_class")));
	
	CHECK(Finder.GetMatches().Num() == 1);
	::TArray<CExprClassDefinition*> ClassList = Finder.GetBaseMatchesAs<CExprClassDefinition>();
	REQUIRE(ClassList.Num() == 1);
	CHECK(ClassList[0]->_Class.GetName().AsString() == "base_class");
}


TEST_CASE_METHOD(CMatcherBaseTest, "NewVerseMatcher::ModuleByName", "[VerseMatcher]")
{
	using namespace uLang;
	const uLang::CUTF8String MatcherTestsVerseScript = GetResourcePath("testVerseFiles", "matcherTest.verse");
	
	uLang::TSRef<uLang::CSemanticProgram> Program = uLang::TSRef<uLang::CSemanticProgram>::New();
	uLang::SBuildResults Result = ParseVerseOneFileHelper(MatcherTestsVerseScript, Program);
	REQUIRE_FALSE(Result.HasFailure());

	Matcher::FMatcherFinder Finder{*Program};
	Finder.Run(Matcher::ModuleDefinition(Matcher::HasName("BaseModule")));
	
	CHECK(Finder.GetMatches().Num() == 1);
	::TArray<CExprModuleDefinition*> ModuleList = Finder.GetBaseMatchesAs<CExprModuleDefinition>();
	REQUIRE(ModuleList.Num() == 1);
	CHECK(ModuleList[0]->_Name == "BaseModule");
}

TEST_CASE_METHOD(CMatcherBaseTest, "NewVerseMatcher::ClassByNameBound", "[VerseMatcher]")
{
	using namespace uLang;
	const uLang::CUTF8String MatcherTestsVerseScript = GetResourcePath("testVerseFiles", "matcherTest.verse");
	
	uLang::TSRef<uLang::CSemanticProgram> Program = uLang::TSRef<uLang::CSemanticProgram>::New();
	uLang::SBuildResults Result = ParseVerseOneFileHelper(MatcherTestsVerseScript, Program);
	REQUIRE_FALSE(Result.HasFailure());

	Matcher::FMatcherFinder Finder{*Program};
	Finder.Run(Matcher::ClassDefinition(Matcher::HasName("base_class").Bind("MyClass")));
	
	CHECK(Finder.GetMatches().Num() == 1);
	::TArray<CExprClassDefinition*> ClassList = Finder.GetBoundMatchesAs<CExprClassDefinition>("MyClass");
	REQUIRE(ClassList.Num() == 1);
	CHECK(ClassList[0]->_Class.GetName().AsString() == "base_class");
}

TEST_CASE_METHOD(CMatcherBaseTest, "NewVerseMatcher::ClassByNameInsideModuleByName", "[VerseMatcher]")
{
	using namespace uLang;
	const uLang::CUTF8String MatcherTestsVerseScript = GetResourcePath("testVerseFiles", "matcherTest.verse");
	
	uLang::TSRef<uLang::CSemanticProgram> Program = uLang::TSRef<uLang::CSemanticProgram>::New();
	uLang::SBuildResults Result = ParseVerseOneFileHelper(MatcherTestsVerseScript, Program);
	REQUIRE_FALSE(Result.HasFailure());

	Matcher::FMatcherFinder Finder{*Program};
	Finder.Run(
	Matcher::ModuleDefinition(
		Matcher::HasName("BaseModule"), Contains(
			Matcher::ClassDefinition(
				Matcher::HasName("base_class")).
			Bind("MyClass"))
	).
	Bind("MyModule"));
	
	CHECK(Finder.GetMatches().Num() == 1);
	::TArray<CExprModuleDefinition*> ModuleList = Finder.GetBoundMatchesAs<CExprModuleDefinition>("MyModule");
	REQUIRE(ModuleList.Num() == 1);
	CHECK(ModuleList[0]->_Name == "BaseModule");

	::TArray<CExprClassDefinition*> ClassList = Finder.GetBoundMatchesAs<CExprClassDefinition>("MyClass");
	REQUIRE(ClassList.Num() == 1);
	CHECK(ClassList[0]->_Class.GetName().AsString() == "base_class");
}

TEST_CASE_METHOD(CMatcherBaseTest, "NewVerseMatcher::ClassByNotNameInsideModuleByName", "[VerseMatcher]")
{
	using namespace uLang;
	const uLang::CUTF8String MatcherTestsVerseScript = GetResourcePath("testVerseFiles", "matcherTest.verse");
	
	uLang::TSRef<uLang::CSemanticProgram> Program = uLang::TSRef<uLang::CSemanticProgram>::New();
	uLang::SBuildResults Result = ParseVerseOneFileHelper(MatcherTestsVerseScript, Program);
	REQUIRE_FALSE(Result.HasFailure());

	Matcher::FMatcherFinder Finder{*Program};
	Finder.Run(
	Matcher::ModuleDefinition(
		Matcher::HasName("BaseModule"), Contains(
			Matcher::ClassDefinition(
				Unless(Matcher::HasName("base_class"))).
			Bind("MyClass"))
	).
	Bind("MyModule"));
	
	CHECK(Finder.GetMatches().Num() == 2);
	::TArray<CExprModuleDefinition*> ModuleList = Finder.GetBoundMatchesAs<CExprModuleDefinition>("MyModule");
	
	REQUIRE(ModuleList.Num() == 1);
	CHECK(ModuleList[0]->_Name == "BaseModule");
	
	::TArray<CExprClassDefinition*> ClassList = Finder.GetBoundMatchesAs<CExprClassDefinition>("MyClass");
	REQUIRE(ClassList.Num() == 2);
	CHECK(ClassList.FindByPredicate([](const CExprClassDefinition* ClassDefinition)-> bool{ return ClassDefinition->_Class.GetName().AsString() == "derived_class_1"; }));
	CHECK(ClassList.FindByPredicate([](const CExprClassDefinition* ClassDefinition)-> bool{ return ClassDefinition->_Class.GetName().AsString() == "derived_class_2"; }));
}


TEST_CASE_METHOD(CMatcherBaseTest, "NewVerseMatcher::BySuperClassTwoPass", "[VerseMatcher]")
{
	using namespace uLang;
	const uLang::CUTF8String MatcherTestsVerseScript = GetResourcePath("testVerseFiles", "matcherTest.verse");
	
	uLang::TSRef<uLang::CSemanticProgram> Program = uLang::TSRef<uLang::CSemanticProgram>::New();
	uLang::SBuildResults Result = ParseVerseOneFileHelper(MatcherTestsVerseScript, Program);
	REQUIRE_FALSE(Result.HasFailure());

	Matcher::FMatcherFinder Finder{*Program};
	Finder.Run(Matcher::ClassDefinition(
				Matcher::HasName("base_class")).
			Bind("MyBaseClass"));
	REQUIRE(Finder.GetMatches().Num() == 1);
	CExprClassDefinition* BaseClassDefinition = Finder.FirstBoundMatch<CExprClassDefinition>("MyBaseClass");
	
	REQUIRE(BaseClassDefinition);
	CHECK(BaseClassDefinition->_Class.GetName().AsString() == "base_class");

	Finder.Run(Matcher::ClassDefinition(
				Matcher::HasSuperClass(BaseClassDefinition)).
			Bind("MyDerivedClass"));
	CHECK(Finder.GetMatches().Num() == 2);
	::TArray<CExprClassDefinition*> ClassList = Finder.GetBoundMatchesAs<CExprClassDefinition>("MyDerivedClass");
	CHECK(ClassList.Num() == 2);
	CHECK(ClassList.FindByPredicate([](const CExprClassDefinition* ClassDefinition)-> bool{ return ClassDefinition->_Class.GetName().AsString() == "derived_class_1"; }));
	CHECK(ClassList.FindByPredicate([](const CExprClassDefinition* ClassDefinition)-> bool{ return ClassDefinition->_Class.GetName().AsString() == "derived_class_2"; }));
}

TEST_CASE_METHOD(CMatcherBaseTest, "NewVerseMatcher::multiFile", "[VerseMatcher]")
{
	using namespace uLang;
	const uLang::CUTF8String Module1VerseScript = GetResourcePath("testVerseFiles", "matcherTestModule1.verse");
	const uLang::CUTF8String Module2VerseScript = GetResourcePath("testVerseFiles", "matcherTestModule2.verse");

	uLang::TSRef<uLang::CSemanticProgram> Program = uLang::TSRef<uLang::CSemanticProgram>::New();
	uLang::SBuildResults Result = ParseVerseFilesHelper({Module1VerseScript, Module2VerseScript}, Program);
	REQUIRE_FALSE(Result.HasFailure());

	Matcher::FMatcherFinder Finder{*Program};
	Finder.Run(Matcher::ClassDefinition().
			Bind("MyClass"));
	::TArray<CExprClassDefinition*> ClassList = Finder.GetBoundMatchesAs<CExprClassDefinition>("MyClass");
	CHECK(ClassList.Num() == 6);
	CHECK(ClassList.FilterByPredicate([](const CExprClassDefinition* ClassDefinition)-> bool{ return ClassDefinition->_Class.GetName().AsString() == "base_class"; }).Num() == 2);
	CHECK(ClassList.FindByPredicate([](const CExprClassDefinition* ClassDefinition)-> bool{ return ClassDefinition->_Class.GetName().AsString() == "derived_class_1_1"; }));
	CHECK(ClassList.FindByPredicate([](const CExprClassDefinition* ClassDefinition)-> bool{ return ClassDefinition->_Class.GetName().AsString() == "derived_class_2_1"; }));
	CHECK(ClassList.FindByPredicate([](const CExprClassDefinition* ClassDefinition)-> bool{ return ClassDefinition->_Class.GetName().AsString() == "derived_class_1_2"; }));
	CHECK(ClassList.FindByPredicate([](const CExprClassDefinition* ClassDefinition)-> bool{ return ClassDefinition->_Class.GetName().AsString() == "derived_class_2_2"; }));
}

TEST_CASE_METHOD(CMatcherBaseTest, "NewVerseMatcher::multiFileBySuperclass", "[VerseMatcher]")
{
	using namespace uLang;
	const uLang::CUTF8String Module1VerseScript = GetResourcePath("testVerseFiles", "matcherTestModule1.verse");
	const uLang::CUTF8String Module2VerseScript = GetResourcePath("testVerseFiles", "matcherTestModule2.verse");

	uLang::TSRef<uLang::CSemanticProgram> Program = uLang::TSRef<uLang::CSemanticProgram>::New();
	uLang::SBuildResults Result = ParseVerseFilesHelper({Module1VerseScript, Module2VerseScript}, Program);
	REQUIRE_FALSE(Result.HasFailure());

	CExprClassDefinition* Module1BaseClass = Matcher::FMatcherFinder{*Program}.Run(
	Matcher::ModuleDefinition(
		Matcher::HasName("BaseModule1"), Contains(
			Matcher::ClassDefinition(
				Matcher::HasName("base_class")).
			Bind("MyBaseClass"))
	).
	Bind("MyModule")).FirstBoundMatch<CExprClassDefinition>("MyBaseClass");
	REQUIRE(Module1BaseClass);

	::TArray<CExprClassDefinition*> ClassList = 
		Matcher::FMatcherFinder{*Program}.Run(
			Matcher::ClassDefinition(
				Matcher::HasSuperClass(Module1BaseClass)).Bind("MyDerivedClass")).
	GetBoundMatchesAs<CExprClassDefinition>("MyDerivedClass");
	
	CHECK(ClassList.Num() == 2);
	CHECK(ClassList.FindByPredicate([](const CExprClassDefinition* ClassDefinition)-> bool{ return ClassDefinition->_Class.GetName().AsString() == "derived_class_1_1"; }));
	CHECK(ClassList.FindByPredicate([](const CExprClassDefinition* ClassDefinition)-> bool{ return ClassDefinition->_Class.GetName().AsString() == "derived_class_2_1"; }));
}

TEST_CASE_METHOD(CMatcherBaseTest, "NewVerseMatcher::ThenGetLists", "[VerseMatcher]")
{
	using namespace uLang;
	uLang::TSRef<uLang::CSemanticProgram> Program = uLang::TSRef<uLang::CSemanticProgram>::New();
	uLang::SBuildResults Result = ParseSnippetMapHelper({{"matcherPredicates.verse", MatcherPredicateFixtureSource}}, Program);
	REQUIRE_FALSE(Result.HasFailure());

	Matcher::FMatcherFinder Finder{*Program};
	::TArray<TTuple<CExprClassDefinition*, CExprDataDefinition*>> Pairs = Finder.Run(
		Matcher::ClassDefinition(Matcher::MemberDefinitions(Matcher::DataDefinition().Bind("DataDef")).
			Bind("ClassDef"))
		).GetBoundMatchesAs<CExprClassDefinition, CExprDataDefinition>("ClassDef", "DataDef");
	CHECK(Pairs.Num() == 5);

	// Every pair must report the class that actually encloses the data definition.
	for (const TPair<CExprClassDefinition*, CExprDataDefinition*>& Pair : Pairs)
	{
		REQUIRE(Pair.Get<0>());
		REQUIRE(Pair.Get<1>());
		const CUTF8String MemberName = Pair.Get<1>()->_DataMember->GetName().AsString();
		const CUTF8String OwnerName = Pair.Get<0>()->_Class.GetName().AsString();
		if (MemberName == "Base" || MemberName == "Derived" || MemberName == "Count")
		{
			CHECK(OwnerName == "holder_class");
		}
		else if (MemberName == "DerivedValue")
		{
			CHECK(OwnerName == "derived_class_1");
		}
		else if (MemberName == "Value")
		{
			CHECK(OwnerName == "base_class");
		}
	}

	// The optional match function filters pairs.
	::TArray<TTuple<CExprClassDefinition*, CExprDataDefinition*>> CountPairs = Finder.Run(
		Matcher::ClassDefinition(Matcher::MemberDefinitions(Matcher::DataDefinition(Matcher::HasName("Count")).Bind("DataDef")).
			Bind("ClassDef"))
		).GetBoundMatchesAs<CExprClassDefinition, CExprDataDefinition>("ClassDef", "DataDef");
	REQUIRE(CountPairs.Num() == 1);
	CHECK(CountPairs[0].Get<0>()->_Class.GetName().AsString() == "holder_class");

	// GetListFirst reports the enclosing classes. holder_class has three matching members, so a
	// naive implementation appends it three times; the list should name each class once.
	::TArray<CExprClassDefinition*> Owners = Finder.Run(
		Matcher::ClassDefinition(Matcher::MemberDefinitions(Matcher::DataDefinition().Bind("DataDef")).
			Bind("ClassDef"))
		).GetBoundMatchesAs<CExprClassDefinition>("ClassDef");
	CHECK(Owners.Num() == 3);
	CHECK(Owners.FindByPredicate([](const CExprClassDefinition* ClassDef) -> bool { return ClassDef->_Class.GetName().AsString() == "base_class"; }));
	CHECK(Owners.FindByPredicate([](const CExprClassDefinition* ClassDef) -> bool { return ClassDef->_Class.GetName().AsString() == "derived_class_1"; }));
	CHECK(Owners.FindByPredicate([](const CExprClassDefinition* ClassDef) -> bool { return ClassDef->_Class.GetName().AsString() == "holder_class"; }));
}

TEST_CASE_METHOD(CMatcherBaseTest, "NewVerseMatcher::MatchEqual", "[VerseMatcher]")
{
	using namespace uLang;
	uLang::TSRef<uLang::CSemanticProgram> Program = uLang::TSRef<uLang::CSemanticProgram>::New();
	uLang::SBuildResults Result = ParseSnippetMapHelper({{"matcherPredicates.verse", MatcherPredicateFixtureSource}}, Program);
	REQUIRE_FALSE(Result.HasFailure());

	CExprClassDefinition* BaseClassDef = Matcher::FMatcherFinder{*Program}.Run(Matcher::ClassDefinition(Matcher::HasName("base_class"))).FirstBaseMatch<CExprClassDefinition>();
	REQUIRE(BaseClassDef);

	::TArray<CExprClassDefinition*> Matched = Matcher::FMatcherFinder{*Program}.Run(Matcher::ClassDefinition(Matcher::Equal(BaseClassDef))).GetBaseMatchesAs<CExprClassDefinition>();

	REQUIRE(Matched.Num() == 1);
	CHECK(Matched[0] == BaseClassDef);

	// Composes with the other predicates.
	::TArray<CExprClassDefinition*> FoundWithNameAlso = Matcher::FMatcherFinder{*Program}.Run(Matcher::ClassDefinition(Matcher::Equal(BaseClassDef), Matcher::HasName("base_class"))).GetBaseMatchesAs<CExprClassDefinition>();
	CHECK(FoundWithNameAlso.Num() == 1);
	::TArray<CExprClassDefinition*> FoundWithBadName = Matcher::FMatcherFinder{*Program}.Run(Matcher::ClassDefinition(Matcher::Equal(BaseClassDef), Matcher::HasName("holder_class"))).GetBaseMatchesAs<CExprClassDefinition>();
	CHECK(FoundWithBadName.IsEmpty());
}

TEST_CASE_METHOD(CMatcherBaseTest, "NewVerseMatcher::TypePredicates", "[VerseMatcher]")
{
	using namespace uLang;
	uLang::TSRef<uLang::CSemanticProgram> Program = uLang::TSRef<uLang::CSemanticProgram>::New();
	uLang::SBuildResults Result = ParseSnippetMapHelper({{"matcherPredicates.verse", MatcherPredicateFixtureSource}}, Program);
	REQUIRE_FALSE(Result.HasFailure());

	Matcher::FMatcherFinder Finder{*Program};
	CExprClassDefinition* BaseClassDef = Finder.Run(Matcher::ClassDefinition(Matcher::HasName("base_class"))).FirstBaseMatch<CExprClassDefinition>();
	REQUIRE(BaseClassDef);
	CExprClassDefinition* DerivedClassDef = Finder.Run(Matcher::ClassDefinition(Matcher::HasName("derived_class_1"))).FirstBaseMatch<CExprClassDefinition>();
	REQUIRE(DerivedClassDef);
	CExprClassDefinition* HolderClassDef = Finder.Run(Matcher::ClassDefinition(Matcher::HasName("holder_class"))).FirstBaseMatch<CExprClassDefinition>();
	REQUIRE(HolderClassDef);

	// DataHasType matches on the exact class, not on subtypes. Scoped to holder_class this is Base
	// only: Derived is a base_class subtype, and the comparison is on the exact class pointer.
	::TArray<CExprDataDefinition*> HolderBaseTyped = Finder.Run(
		Matcher::DataDefinition(Matcher::Type(Matcher::Equal(BaseClassDef))), HolderClassDef).GetBaseMatchesAs<CExprDataDefinition>();
	REQUIRE(HolderBaseTyped.Num() == 1);
	CHECK(HolderBaseTyped[0]->_DataMember->GetName().AsString() == "Base");

	// Over the whole program it also picks up the locals in UseBases, whose type is inferred from
	// MakeBase's declared return type - control-scope bindings are data definitions too.
	::TArray<CExprDataDefinition*> BaseTyped = Finder.Run(
		Matcher::DataDefinition(Matcher::Type(Matcher::Equal(BaseClassDef)))).GetBaseMatchesAs<CExprDataDefinition>();
	CHECK(BaseTyped.Num() == 3);
	CHECK(BaseTyped.FilterByPredicate([](const CExprDataDefinition* DataDef) -> bool { return DataDef->_DataMember->GetName().AsString() == "Base"; }).Num() == 1);
	CHECK(BaseTyped.FilterByPredicate([](const CExprDataDefinition* DataDef) -> bool { return DataDef->_DataMember->GetName().AsString() == "Local1"; }).Num() == 1);
	CHECK(BaseTyped.FilterByPredicate([](const CExprDataDefinition* DataDef) -> bool { return DataDef->_DataMember->GetName().AsString() == "Local2"; }).Num() == 1);

	::TArray<CExprDataDefinition*> DerivedTyped = Finder.Run(
		Matcher::DataDefinition(Matcher::Type(Matcher::Equal(DerivedClassDef)))).GetBaseMatchesAs<CExprDataDefinition>();
	REQUIRE(DerivedTyped.Num() == 1);
	CHECK(DerivedTyped[0]->_DataMember->GetName().AsString() == "Derived");

	// FunctionHasReturnType: MakeBase returns base_class, MakeInt returns int.
	::TArray<CExprFunctionDefinition*> ReturnsBase = Finder.Run(
		Matcher::FunctionDefinition(Matcher::ReturnType(Matcher::Equal(BaseClassDef)))).GetBaseMatchesAs<CExprFunctionDefinition>();
	REQUIRE(ReturnsBase.Num() == 1);
	CHECK(ReturnsBase[0]->_Function->GetName().AsString() == "MakeBase");

	::TArray<CExprFunctionDefinition*> ReturnsDerived = Finder.Run(
		Matcher::FunctionDefinition(Matcher::ReturnType(Matcher::Equal(DerivedClassDef)))).GetBaseMatchesAs<CExprFunctionDefinition>();
	CHECK(ReturnsDerived.IsEmpty());

	// ArchetypeIsOfClass distinguishes the two classes and never mixes them up.
	::TArray<CExprArchetypeInstantiation*> BaseArchetypes = Finder.Run(
		Matcher::ArchetypeInstantiation(Matcher::ReturnType(Matcher::Equal(BaseClassDef)))).GetBaseMatchesAs<CExprArchetypeInstantiation>();
	::TArray<CExprArchetypeInstantiation*> DerivedArchetypes = Finder.Run(
		Matcher::ArchetypeInstantiation(Matcher::ReturnType(Matcher::Equal(DerivedClassDef)))).GetBaseMatchesAs<CExprArchetypeInstantiation>();
	CHECK(BaseArchetypes.Num() == 2);
	CHECK(DerivedArchetypes.Num() == 1);
	for (CExprArchetypeInstantiation* BaseArchetype : BaseArchetypes)
	{
		CHECK_FALSE(DerivedArchetypes.Contains(BaseArchetype));
	}

	// IdentifierIsOfTypeClass: base_class is referenced as a supertype, a member type and a return type.
	::TArray<CExprIdentifierClass*> IdentifiersOfTypeClass = Finder.Run(
		Matcher::ClassIdentifier(Matcher::Definition(Matcher::Equal(BaseClassDef)))).GetBaseMatchesAs<CExprIdentifierClass>();
	CHECK(IdentifiersOfTypeClass.Num() >= 1);
}

TEST_CASE_METHOD(CMatcherBaseTest, "NewVerseMatcher::InvocationPredicates", "[VerseMatcher]")
{
	using namespace uLang;
	uLang::TSRef<uLang::CSemanticProgram> Program = uLang::TSRef<uLang::CSemanticProgram>::New();
	uLang::SBuildResults Result = ParseSnippetMapHelper({{"matcherPredicates.verse", MatcherPredicateFixtureSource}}, Program);
	REQUIRE_FALSE(Result.HasFailure());

	CExprFunctionDefinition* MakeBaseDef = Matcher::FMatcherFinder{*Program}.Run(
		Matcher::FunctionDefinition(Matcher::HasName("MakeBase"))).FirstBaseMatch<CExprFunctionDefinition>();
	REQUIRE(MakeBaseDef);
	CExprFunctionDefinition* MakeIntDef = Matcher::FMatcherFinder{*Program}.Run(
		Matcher::FunctionDefinition(Matcher::HasName("MakeInt"))).FirstBaseMatch<CExprFunctionDefinition>();
	REQUIRE(MakeIntDef);

	CFunction* MakeBaseFunction = &*MakeBaseDef->_Function;
	CFunction* MakeIntFunction = &*MakeIntDef->_Function;

	// UseBases calls MakeBase twice; nothing calls MakeInt.
	Matcher::FMatcherFinder Finder{*Program};
	CHECK( Finder.Run(
		Matcher::Invocation(Matcher::Callee(Matcher::FunctionIdentifier(Matcher::Definition(Matcher::Equal(MakeBaseDef)))))).GetMatches().Num() == 2);
	CHECK( Finder.Run(
		Matcher::Invocation(Matcher::Callee(Matcher::FunctionIdentifier(Matcher::Definition(Matcher::Equal(MakeIntDef)))))).GetMatches().IsEmpty());

	// IdentifierIsFunction sees the callee identifier nodes themselves.
	CHECK( Finder.Run(
		Matcher::FunctionIdentifier(Matcher::Definition(Matcher::Equal(MakeBaseDef)))).GetMatches().Num() == 2);
	CHECK( Finder.Run(
		Matcher::FunctionIdentifier(Matcher::Definition(Matcher::Equal(MakeIntDef)))).GetMatches().IsEmpty());

	// Reaching the call sites from their enclosing function via a Then chain.
	Finder.Run( Matcher::FunctionDefinition(
		Matcher::Body(
			Matcher::Contains(
				Matcher::Invocation(
					Matcher::Callee(
						Matcher::FunctionIdentifier(Matcher::Definition(Matcher::Equal(MakeBaseDef)))).Bind("Callee"))))).Bind("Caller"));
	::TArray<CExprFunctionDefinition*> Callers = Finder.GetBoundMatchesAs<CExprFunctionDefinition>("Caller");
	REQUIRE(Callers.Num() == 1);
	CHECK(Callers[0]->_Function->GetName().AsString() == "UseBases");
}

TEST_CASE_METHOD(CMatcherBaseTest, "NewVerseMatcher::NullArgumentPredicates", "[VerseMatcher]")
{
	using namespace uLang;
	uLang::TSRef<uLang::CSemanticProgram> Program = uLang::TSRef<uLang::CSemanticProgram>::New();
	uLang::SBuildResults Result = ParseSnippetMapHelper({{"matcherPredicates.verse", MatcherPredicateFixtureSource}}, Program);
	REQUIRE_FALSE(Result.HasFailure());

	// First()/First2() return null when nothing matched, so a null subject is a normal way to reach
	// these predicates. Each must simply not match rather than dereference the null.
	CHECK(Matcher::FMatcherFinder{*Program}.Run(
		Matcher::ClassDefinition(Matcher::HasSuperClass(nullptr))).GetBaseMatchesAs<CExprClassDefinition>().IsEmpty());
}


TEST_CASE_METHOD(CMatcherBaseTest, "NewVerseMatcher::GetListMap", "[VerseMatcher]")
{
	using namespace uLang;
	const uLang::CUTF8String MatcherTestsVerseScript = GetResourcePath("testVerseFiles", "matcherTest.verse");
	
	uLang::TSRef<uLang::CSemanticProgram> Program = uLang::TSRef<uLang::CSemanticProgram>::New();
	uLang::SBuildResults Result = ParseVerseOneFileHelper(MatcherTestsVerseScript, Program);
	REQUIRE_FALSE(Result.HasFailure());

	Matcher::FMatcherFinder Finder{*Program};
	Finder.Run(Matcher::ClassDefinition(
				Matcher::HasName("base_class")).
			Bind("MyBaseClass"));
	REQUIRE(Finder.GetMatches().Num() == 1);
	CExprClassDefinition* BaseClassDefinition = Finder.FirstBoundMatch<CExprClassDefinition>("MyBaseClass");
	
	REQUIRE(BaseClassDefinition);
	CHECK(BaseClassDefinition->_Class.GetName().AsString() == "base_class");

	::TArray<FString> ClassList = Finder.Run(Matcher::ClassDefinition(
				Matcher::HasSuperClass(BaseClassDefinition)).
				Bind("MyDerivedClass")).GetMatchListMap<CExprClassDefinition>([](const CExprClassDefinition& ExprDefinition)
				{
					return FString(ExprDefinition._Class.GetName().AsString().AsCString());
				}, "MyDerivedClass");
	
	CHECK(ClassList.Num() == 2);
	CHECK(ClassList.Find("derived_class_1") >= 0);
	CHECK(ClassList.Find("derived_class_2") >= 0);
}

TEST_CASE_METHOD(CMatcherBaseTest, "NewVerseMatcher::GetListMapName", "[VerseMatcher]")
{
	using namespace uLang;
	const uLang::CUTF8String MatcherTestsVerseScript = GetResourcePath("testVerseFiles", "matcherTest.verse");
	
	uLang::TSRef<uLang::CSemanticProgram> Program = uLang::TSRef<uLang::CSemanticProgram>::New();
	uLang::SBuildResults Result = ParseVerseOneFileHelper(MatcherTestsVerseScript, Program);
	REQUIRE_FALSE(Result.HasFailure());

	Matcher::FMatcherFinder Finder{*Program};
	Finder.Run(Matcher::ClassDefinition(
				Matcher::HasName("base_class")).
			Bind("MyBaseClass"));
	REQUIRE(Finder.GetMatches().Num() == 1);
	CExprClassDefinition* BaseClassDefinition = Finder.FirstBoundMatch<CExprClassDefinition>("MyBaseClass");
	
	REQUIRE(BaseClassDefinition);
	CHECK(BaseClassDefinition->_Class.GetName().AsString() == "base_class");

	::TArray<FString> ClassList = Finder.Run(Matcher::ClassDefinition(
				Matcher::HasSuperClass(BaseClassDefinition)).
				Bind("MyDerivedClass")).GetBoundMatchesNames("MyDerivedClass");
	
	CHECK(ClassList.Num() == 2);
	CHECK(ClassList.Find("derived_class_1") >= 0);
	CHECK(ClassList.Find("derived_class_2") >= 0);
}

TEST_CASE_METHOD(CMatcherBaseTest, "NewVerseMatcher::IfConditionTests", "[VerseMatcher]")
{
	using namespace uLang;
	using namespace Matcher;
	const uLang::CUTF8String MatchAttrTestsVerseScript = GetResourcePath("testVerseFiles", "codeWithIf.verse");

	uLang::TSRef<uLang::CSemanticProgram> Program = uLang::TSRef<uLang::CSemanticProgram>::New();
	uLang::SBuildResults Result = ParseVerseOneFileHelper(MatchAttrTestsVerseScript, Program);
	REQUIRE_FALSE(Result.HasFailure());

	FMatcherFinder Finder{*Program};
	Finder.Run(
		IfExpression(
			Condition(
				Contains(
					Invocation(
						Callee(
							FunctionIdentifier(
								Matcher::HasName("failable_3")).Bind("FuncCall")))))));
	::TArray<CExprIdentifierFunction*> FuncCall =
		Finder.GetBoundMatchesAs<CExprIdentifierFunction>("FuncCall"); 
	CHECK(FuncCall.Num() == 1);
}

TEST_CASE_METHOD(CMatcherBaseTest, "NewVerseMatcher::AnyOfTest", "[VerseMatcher]")
{
	using namespace uLang;
	using namespace Matcher;
	const uLang::CUTF8String MatchAttrTestsVerseScript = GetResourcePath("testVerseFiles", "manyClasses.verse");

	uLang::TSRef<uLang::CSemanticProgram> Program = uLang::TSRef<uLang::CSemanticProgram>::New();
	uLang::SBuildResults Result = ParseVerseOneFileHelper(MatchAttrTestsVerseScript, Program);
	REQUIRE_FALSE(Result.HasFailure());

	FMatcherFinder Finder{*Program};

	CExprClassDefinition* BaseClass1 = Finder.Run(Matcher::ClassDefinition(Matcher::HasName("base_class_1"))).FirstBaseMatch<CExprClassDefinition>();
	REQUIRE(BaseClass1);
	CExprClassDefinition* BaseClass2 = Finder.Run(Matcher::ClassDefinition(Matcher::HasName("base_class_2"))).FirstBaseMatch<CExprClassDefinition>();
	REQUIRE(BaseClass2);
	CExprClassDefinition* BaseClass3 = Finder.Run(Matcher::ClassDefinition(Matcher::HasName("base_class_3"))).FirstBaseMatch<CExprClassDefinition>();
	REQUIRE(BaseClass3);

	Finder.Run(
		ClassDefinition(
			Matcher::AnyOf(	HasSuperClass(BaseClass1), HasSuperClass(BaseClass2))));
	::TArray<CExprClassDefinition*> ClassList =
		Finder.GetBaseMatchesAs<CExprClassDefinition>(); 	
	CHECK(ClassList.Num() == 2);
	CHECK(ClassList.FindByPredicate([](const CExprClassDefinition* ClassDef)-> bool{ return ClassDef->_Class.GetName().AsString() == "derived_class_1"; }));
	CHECK(ClassList.FindByPredicate([](const CExprClassDefinition* ClassDef)-> bool{ return ClassDef->_Class.GetName().AsString() == "derived_class_2"; }));

}

TEST_CASE_METHOD(CMatcherBaseTest, "NewVerseMatcher::AttributeTests", "[VerseMatcher]")
{
	using namespace uLang;
	const uLang::CUTF8String MatchAttrTestsVerseScript = GetResourcePath("testVerseFiles", "matchAttributeTest.verse");

	uLang::TSRef<uLang::CSemanticProgram> Program = uLang::TSRef<uLang::CSemanticProgram>::New();
	uLang::SBuildResults Result = ParseVerseOneFileHelper(MatchAttrTestsVerseScript, Program);
	REQUIRE_FALSE(Result.HasFailure());

	CExprModuleDefinition* TestModuleDef = Matcher::FMatcherFinder{*Program}.Run(
		Matcher::ModuleDefinition(Matcher::HasName("TestModule"))).FirstBaseMatch<CExprModuleDefinition>(); 
	REQUIRE(TestModuleDef);

	CExprClassDefinition* AttributeClass = Matcher::FMatcherFinder{*Program}.Run(
		Matcher::ClassDefinition(Matcher::HasName("my_class_attrib"))).FirstBaseMatch<CExprClassDefinition>();
	REQUIRE(AttributeClass);

	CExprClassDefinition* UnusedAttributeClass = Matcher::FMatcherFinder{*Program}.Run(
		Matcher::ClassDefinition(Matcher::HasName("unused_attrib"))).FirstBaseMatch<CExprClassDefinition>();
	REQUIRE(UnusedAttributeClass);

	::TArray<CExprClassDefinition*> ClassList = Matcher::FMatcherFinder{*Program}.Run(
		Matcher::ClassDefinition(), 
		TestModuleDef).GetBaseMatchesAs<CExprClassDefinition>();
	CHECK(ClassList.Num() == 2);
	CHECK(ClassList.FindByPredicate([](const CExprClassDefinition* ClassDefinition)-> bool{ return ClassDefinition->_Class.GetName().AsString() == "no_attr_class"; }));
	CHECK(ClassList.FindByPredicate([](const CExprClassDefinition* ClassDefinition)-> bool{ return ClassDefinition->_Class.GetName().AsString() == "with_attr_class"; }));

	::TArray<CExprClassDefinition*> ClassList_WithAnyAttribute = Matcher::FMatcherFinder{*Program}.Run(
		Matcher::ClassDefinition(Matcher::Attributes()), 
		TestModuleDef).GetBaseMatchesAs<CExprClassDefinition>();
	CHECK(ClassList_WithAnyAttribute.Num() == 1);
	CHECK(ClassList_WithAnyAttribute.FindByPredicate([](const CExprClassDefinition* ClassDefinition)-> bool{ return ClassDefinition->_Class.GetName().AsString() == "with_attr_class"; }));
	
	::TArray<CExprClassDefinition*> ClassList_WithMyAttribute = Matcher::FMatcherFinder{*Program}.Run(
		Matcher::ClassDefinition(Matcher::Attributes(Matcher::Definition(Matcher::Equal(AttributeClass)))), 
		TestModuleDef).GetBaseMatchesAs<CExprClassDefinition>();
	CHECK(ClassList_WithMyAttribute.Num() == 1);
	CHECK(ClassList_WithMyAttribute.FindByPredicate([](const CExprClassDefinition* ClassDefinition)-> bool{ return ClassDefinition->_Class.GetName().AsString() == "with_attr_class"; }));

	::TArray<CExprClassDefinition*> ClassList_WithUnusedAttribute = Matcher::FMatcherFinder{*Program}.Run(
		Matcher::ClassDefinition(Matcher::Attributes(Matcher::Definition(Matcher::Equal(UnusedAttributeClass)))), 
		TestModuleDef).GetBaseMatchesAs<CExprClassDefinition>();
	CHECK(ClassList_WithUnusedAttribute.IsEmpty());
}


}

PRAGMA_ENABLE_EXPERIMENTAL_WARNINGS
