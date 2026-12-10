// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include <catch2/catch_test_macros.hpp>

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

// Fixture for the predicate/traversal coverage below. It deliberately contains, in one module:
//   - a class hierarchy (base_class / derived_class_1)               -> ClassHasSuperClass, MatchEqual
//   - class-typed data members (holder_class.Base / .Derived)        -> DataHasType
//   - functions returning a class and returning a non-class          -> FunctionHasReturnType
//   - archetype instantiations of both classes                       -> ArchetypeIsOfClass
//   - two calls to MakeBase and none to MakeInt                      -> CalleeIsFunction, IdentifierIsFunction
//   - classes with differing member counts (1, 1, 3)                 -> GetListBoth / GetListFirst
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


TEST_CASE_METHOD(CMatcherBaseTest, "VerseMatcher::basicClass", "[VerseMatcher]")
{
	using namespace uLang;
	const uLang::CUTF8String MatcherTestsVerseScript = GetResourcePath("testVerseFiles", "matcherTest.verse");

	uLang::TSRef<uLang::CSemanticProgram> Program = uLang::TSRef<uLang::CSemanticProgram>::New();
	uLang::SBuildResults Result = ParseVerseOneFileHelper(MatcherTestsVerseScript, Program);
	REQUIRE_FALSE(Result.HasFailure());

	uLang::TArray<CExprClassDefinition*> ClassList = TAstMatcher<CExprClassDefinition, EAstNodeType::Definition_Class>().GetList(
		*Program->_AstProject);
	CHECK(ClassList.Num() == 3);
	CHECK(ClassList.FindByPredicate([](const CExprClassDefinition* ClassDefinition)-> bool{ return ClassDefinition->_Class.GetName().AsString() == "base_class"; }));
	CHECK(ClassList.FindByPredicate([](const CExprClassDefinition* ClassDefinition)-> bool{ return ClassDefinition->_Class.GetName().AsString() == "derived_class_1"; }));
	CHECK(ClassList.FindByPredicate([](const CExprClassDefinition* ClassDefinition)-> bool{ return ClassDefinition->_Class.GetName().AsString() == "derived_class_2"; }));
}

TEST_CASE_METHOD(CMatcherBaseTest, "VerseMatcher::BySuperClass", "[VerseMatcher]")
{
	using namespace uLang;
	const uLang::CUTF8String MatcherTestsVerseScript = GetResourcePath("testVerseFiles", "matcherTest.verse");
	
	uLang::TSRef<uLang::CSemanticProgram> Program = uLang::TSRef<uLang::CSemanticProgram>::New();
	uLang::SBuildResults Result = ParseVerseOneFileHelper(MatcherTestsVerseScript, Program);
	REQUIRE_FALSE(Result.HasFailure());

	CExprClassDefinition* BaseClassDefinition =
	TAstMatcher<CExprClassDefinition, EAstNodeType::Definition_Class>(ClassHasName("base_class")).
	First(*Program->_AstProject);
	REQUIRE(BaseClassDefinition);
	CHECK(BaseClassDefinition->_Class.GetName().AsString() == "base_class");

	uLang::TArray<CExprClassDefinition*> ClassList = TAstMatcher<CExprClassDefinition, EAstNodeType::Definition_Class>(ClassHasSuperClass(BaseClassDefinition)).GetList(
	*Program->_AstProject);
	CHECK(ClassList.Num() == 2);
	CHECK(ClassList.FindByPredicate([](const CExprClassDefinition* ClassDefinition)-> bool{ return ClassDefinition->_Class.GetName().AsString() == "derived_class_1"; }));
	CHECK(ClassList.FindByPredicate([](const CExprClassDefinition* ClassDefinition)-> bool{ return ClassDefinition->_Class.GetName().AsString() == "derived_class_2"; }));
}

TEST_CASE_METHOD(CMatcherBaseTest, "VerseMatcher::multiFile", "[VerseMatcher]")
{
	using namespace uLang;
	const uLang::CUTF8String Module1VerseScript = GetResourcePath("testVerseFiles", "matcherTestModule1.verse");
	const uLang::CUTF8String Module2VerseScript = GetResourcePath("testVerseFiles", "matcherTestModule2.verse");

	uLang::TSRef<uLang::CSemanticProgram> Program = uLang::TSRef<uLang::CSemanticProgram>::New();
	uLang::SBuildResults Result = ParseVerseFilesHelper({Module1VerseScript, Module2VerseScript}, Program);
	REQUIRE_FALSE(Result.HasFailure());

	uLang::TArray<CExprClassDefinition*> ClassList = TAstMatcher<CExprClassDefinition, EAstNodeType::Definition_Class>().GetList(
		*Program->_AstProject);
	CHECK(ClassList.Num() == 6);
	CHECK(ClassList.FilterByPredicate([](const CExprClassDefinition* ClassDefinition)-> bool{ return ClassDefinition->_Class.GetName().AsString() == "base_class"; }).Num() == 2);
	CHECK(ClassList.FindByPredicate([](const CExprClassDefinition* ClassDefinition)-> bool{ return ClassDefinition->_Class.GetName().AsString() == "derived_class_1_1"; }));
	CHECK(ClassList.FindByPredicate([](const CExprClassDefinition* ClassDefinition)-> bool{ return ClassDefinition->_Class.GetName().AsString() == "derived_class_2_1"; }));
	CHECK(ClassList.FindByPredicate([](const CExprClassDefinition* ClassDefinition)-> bool{ return ClassDefinition->_Class.GetName().AsString() == "derived_class_1_2"; }));
	CHECK(ClassList.FindByPredicate([](const CExprClassDefinition* ClassDefinition)-> bool{ return ClassDefinition->_Class.GetName().AsString() == "derived_class_2_2"; }));
}

TEST_CASE_METHOD(CMatcherBaseTest, "VerseMatcher::multiFileBySuperclass", "[VerseMatcher]")
{
	using namespace uLang;
	const uLang::CUTF8String Module1VerseScript = GetResourcePath("testVerseFiles", "matcherTestModule1.verse");
	const uLang::CUTF8String Module2VerseScript = GetResourcePath("testVerseFiles", "matcherTestModule2.verse");

	uLang::TSRef<uLang::CSemanticProgram> Program = uLang::TSRef<uLang::CSemanticProgram>::New();
	uLang::SBuildResults Result = ParseVerseFilesHelper({Module1VerseScript, Module2VerseScript}, Program);
	REQUIRE_FALSE(Result.HasFailure());

	CExprClassDefinition* Module1BaseClass = TAstMatcher<CExprModuleDefinition, EAstNodeType::Definition_Module>(HasModuleName("BaseModule1")).Then(
	TAstMatcher<CExprClassDefinition, EAstNodeType::Definition_Class>(ClassHasName("base_class"))).First(*Program->_AstProject);
	REQUIRE(Module1BaseClass);

	uLang::TArray<CExprClassDefinition*> ClassList = TAstMatcher<CExprClassDefinition, EAstNodeType::Definition_Class>(ClassHasSuperClass(Module1BaseClass)).GetList(
	*Program->_AstProject);
	CHECK(ClassList.Num() == 2);
	CHECK(ClassList.FindByPredicate([](const CExprClassDefinition* ClassDefinition)-> bool{ return ClassDefinition->_Class.GetName().AsString() == "derived_class_1_1"; }));
	CHECK(ClassList.FindByPredicate([](const CExprClassDefinition* ClassDefinition)-> bool{ return ClassDefinition->_Class.GetName().AsString() == "derived_class_2_1"; }));
}

TEST_CASE_METHOD(CMatcherBaseTest, "VerseMatcher::Predicates", "[VerseMatcher]")
{
	using namespace uLang;
	const uLang::CUTF8String MatcherTestsVerseScript = GetResourcePath("testVerseFiles", "matcherTest.verse");
	
	uLang::TSRef<uLang::CSemanticProgram> Program = uLang::TSRef<uLang::CSemanticProgram>::New();
	uLang::SBuildResults Result = ParseVerseOneFileHelper(MatcherTestsVerseScript, Program);
	REQUIRE_FALSE(Result.HasFailure());

	CExprClassDefinition* BaseClassDefinition =
	TAstMatcher<CExprClassDefinition, EAstNodeType::Definition_Class>(ClassHasName("base_class")).
	First(*Program->_AstProject);
	REQUIRE(BaseClassDefinition);
	REQUIRE(BaseClassDefinition->_Class.GetName().AsString() == "base_class");

	
	uLang::TArray<CExprClassDefinition*> Derived1AndSubClass = TAstMatcher<CExprClassDefinition, EAstNodeType::Definition_Class>(
		ClassHasName("derived_class_1") && ClassHasSuperClass(BaseClassDefinition)).
		GetList(*Program->_AstProject);
	CHECK(Derived1AndSubClass.Num() == 1);
	CHECK(Derived1AndSubClass.FindByPredicate([](const CExprClassDefinition* ClassDefinition)-> bool{ return ClassDefinition->_Class.GetName().AsString() == "derived_class_1"; }));
	
	
	uLang::TArray<CExprClassDefinition*> NotSubClass = TAstMatcher<CExprClassDefinition, EAstNodeType::Definition_Class>(
		!ClassHasSuperClass(BaseClassDefinition)).
		GetList(*Program->_AstProject);
	CHECK(NotSubClass.Num() == 1);
	CHECK(NotSubClass.FindByPredicate([](const CExprClassDefinition* ClassDefinition)-> bool{ return ClassDefinition->_Class.GetName().AsString() == "base_class"; }));

	uLang::TArray<CExprClassDefinition*> Derived1OrNotSubClass = TAstMatcher<CExprClassDefinition, EAstNodeType::Definition_Class>(
		ClassHasName("derived_class_1") || !ClassHasSuperClass(BaseClassDefinition)).
		GetList(*Program->_AstProject);
	CHECK(Derived1OrNotSubClass.Num() == 2);
	CHECK(Derived1OrNotSubClass.FindByPredicate([](const CExprClassDefinition* ClassDefinition)-> bool{ return ClassDefinition->_Class.GetName().AsString() == "base_class"; }));
	CHECK(Derived1OrNotSubClass.FindByPredicate([](const CExprClassDefinition* ClassDefinition)-> bool{ return ClassDefinition->_Class.GetName().AsString() == "derived_class_1"; }));
}

TEST_CASE_METHOD(CMatcherBaseTest, "VerseMatcher::ThenGetLists", "[VerseMatcher]")
{
	using namespace uLang;
	uLang::TSRef<uLang::CSemanticProgram> Program = uLang::TSRef<uLang::CSemanticProgram>::New();
	uLang::SBuildResults Result = ParseSnippetMapHelper({{"matcherPredicates.verse", MatcherPredicateFixtureSource}}, Program);
	REQUIRE_FALSE(Result.HasFailure());

	// base_class(1 member) + derived_class_1(1) + holder_class(3). Locals inside module-level
	// functions are data definitions too, but they are not nested under a class so they do not pair.
	uLang::TArray<TPair<CExprClassDefinition*, CExprDataDefinition*>> Pairs =
		TAstMatcher<CExprClassDefinition, EAstNodeType::Definition_Class>().Then(
		TAstMatcher<CExprDataDefinition, EAstNodeType::Definition_Data>()).
		GetListBoth(*Program->_AstProject);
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
	uLang::TArray<TPair<CExprClassDefinition*, CExprDataDefinition*>> CountPairs =
		TAstMatcher<CExprClassDefinition, EAstNodeType::Definition_Class>().Then(
		TAstMatcher<CExprDataDefinition, EAstNodeType::Definition_Data>()).
		GetListBoth(*Program->_AstProject,
			[](CExprClassDefinition&, CExprDataDefinition& DataDef) -> bool
			{
				return DataDef._DataMember->GetName().AsString() == "Count";
			});
	REQUIRE(CountPairs.Num() == 1);
	CHECK(CountPairs[0].Get<0>()->_Class.GetName().AsString() == "holder_class");

	// GetListFirst reports the enclosing classes. holder_class has three matching members, so a
	// naive implementation appends it three times; the list should name each class once.
	uLang::TArray<CExprClassDefinition*> Owners =
		TAstMatcher<CExprClassDefinition, EAstNodeType::Definition_Class>().Then(
		TAstMatcher<CExprDataDefinition, EAstNodeType::Definition_Data>()).
		GetListFirst(*Program->_AstProject);
	CHECK(Owners.Num() == 3);
	CHECK(Owners.FindByPredicate([](const CExprClassDefinition* ClassDef) -> bool { return ClassDef->_Class.GetName().AsString() == "base_class"; }));
	CHECK(Owners.FindByPredicate([](const CExprClassDefinition* ClassDef) -> bool { return ClassDef->_Class.GetName().AsString() == "derived_class_1"; }));
	CHECK(Owners.FindByPredicate([](const CExprClassDefinition* ClassDef) -> bool { return ClassDef->_Class.GetName().AsString() == "holder_class"; }));
}

TEST_CASE_METHOD(CMatcherBaseTest, "VerseMatcher::MatchEqual", "[VerseMatcher]")
{
	using namespace uLang;
	uLang::TSRef<uLang::CSemanticProgram> Program = uLang::TSRef<uLang::CSemanticProgram>::New();
	uLang::SBuildResults Result = ParseSnippetMapHelper({{"matcherPredicates.verse", MatcherPredicateFixtureSource}}, Program);
	REQUIRE_FALSE(Result.HasFailure());

	CExprClassDefinition* BaseClassDef =
		TAstMatcher<CExprClassDefinition, EAstNodeType::Definition_Class>(ClassHasName("base_class")).
		First(*Program->_AstProject);
	REQUIRE(BaseClassDef);

	uLang::TArray<CExprClassDefinition*> Matched =
		TAstMatcher<CExprClassDefinition, EAstNodeType::Definition_Class>(MatchEqual(BaseClassDef)).
		GetList(*Program->_AstProject);
	REQUIRE(Matched.Num() == 1);
	CHECK(Matched[0] == BaseClassDef);

	// Composes with the other predicates.
	CHECK(TAstMatcher<CExprClassDefinition, EAstNodeType::Definition_Class>(
		MatchEqual(BaseClassDef) && ClassHasName("base_class")).
		GetList(*Program->_AstProject).Num() == 1);
	CHECK(TAstMatcher<CExprClassDefinition, EAstNodeType::Definition_Class>(
		MatchEqual(BaseClassDef) && ClassHasName("holder_class")).
		GetList(*Program->_AstProject).IsEmpty());
}

TEST_CASE_METHOD(CMatcherBaseTest, "VerseMatcher::TypePredicates", "[VerseMatcher]")
{
	using namespace uLang;
	uLang::TSRef<uLang::CSemanticProgram> Program = uLang::TSRef<uLang::CSemanticProgram>::New();
	uLang::SBuildResults Result = ParseSnippetMapHelper({{"matcherPredicates.verse", MatcherPredicateFixtureSource}}, Program);
	REQUIRE_FALSE(Result.HasFailure());

	CExprClassDefinition* BaseClassDef =
		TAstMatcher<CExprClassDefinition, EAstNodeType::Definition_Class>(ClassHasName("base_class")).
		First(*Program->_AstProject);
	REQUIRE(BaseClassDef);
	CExprClassDefinition* DerivedClassDef =
		TAstMatcher<CExprClassDefinition, EAstNodeType::Definition_Class>(ClassHasName("derived_class_1")).
		First(*Program->_AstProject);
	REQUIRE(DerivedClassDef);
	CExprClassDefinition* HolderClassDef =
		TAstMatcher<CExprClassDefinition, EAstNodeType::Definition_Class>(ClassHasName("holder_class")).
		First(*Program->_AstProject);
	REQUIRE(HolderClassDef);

	// DataHasType matches on the exact class, not on subtypes. Scoped to holder_class this is Base
	// only: Derived is a base_class subtype, and the comparison is on the exact class pointer.
	uLang::TArray<CExprDataDefinition*> HolderBaseTyped =
		TAstMatcher<CExprDataDefinition, EAstNodeType::Definition_Data>(DataHasType(&BaseClassDef->_Class)).
		GetList(*HolderClassDef);
	REQUIRE(HolderBaseTyped.Num() == 1);
	CHECK(HolderBaseTyped[0]->_DataMember->GetName().AsString() == "Base");

	// Over the whole program it also picks up the locals in UseBases, whose type is inferred from
	// MakeBase's declared return type - control-scope bindings are data definitions too.
	uLang::TArray<CExprDataDefinition*> BaseTyped =
		TAstMatcher<CExprDataDefinition, EAstNodeType::Definition_Data>(DataHasType(&BaseClassDef->_Class)).
		GetList(*Program->_AstProject);
	CHECK(BaseTyped.Num() == 3);
	CHECK(BaseTyped.FilterByPredicate([](const CExprDataDefinition* DataDef) -> bool { return DataDef->_DataMember->GetName().AsString() == "Base"; }).Num() == 1);
	CHECK(BaseTyped.FilterByPredicate([](const CExprDataDefinition* DataDef) -> bool { return DataDef->_DataMember->GetName().AsString() == "Local1"; }).Num() == 1);
	CHECK(BaseTyped.FilterByPredicate([](const CExprDataDefinition* DataDef) -> bool { return DataDef->_DataMember->GetName().AsString() == "Local2"; }).Num() == 1);

	uLang::TArray<CExprDataDefinition*> DerivedTyped =
		TAstMatcher<CExprDataDefinition, EAstNodeType::Definition_Data>(DataHasType(&DerivedClassDef->_Class)).
		GetList(*Program->_AstProject);
	REQUIRE(DerivedTyped.Num() == 1);
	CHECK(DerivedTyped[0]->_DataMember->GetName().AsString() == "Derived");

	// FunctionHasReturnType: MakeBase returns base_class, MakeInt returns int.
	uLang::TArray<CExprFunctionDefinition*> ReturnsBase =
		TAstMatcher<CExprFunctionDefinition, EAstNodeType::Definition_Function>(FunctionHasReturnType(BaseClassDef)).
		GetList(*Program->_AstProject);
	REQUIRE(ReturnsBase.Num() == 1);
	CHECK(ReturnsBase[0]->_Function->GetName().AsString() == "MakeBase");

	CHECK(TAstMatcher<CExprFunctionDefinition, EAstNodeType::Definition_Function>(
		FunctionHasReturnType(DerivedClassDef)).GetList(*Program->_AstProject).IsEmpty());

	// ArchetypeIsOfClass distinguishes the two classes and never mixes them up.
	uLang::TArray<CExprArchetypeInstantiation*> BaseArchetypes =
		TAstMatcher<CExprArchetypeInstantiation, EAstNodeType::Invoke_ArchetypeInstantiation>(
			ArchetypeIsOfClass(&BaseClassDef->_Class)).GetList(*Program->_AstProject);
	uLang::TArray<CExprArchetypeInstantiation*> DerivedArchetypes =
		TAstMatcher<CExprArchetypeInstantiation, EAstNodeType::Invoke_ArchetypeInstantiation>(
			ArchetypeIsOfClass(&DerivedClassDef->_Class)).GetList(*Program->_AstProject);
	CHECK(BaseArchetypes.Num() >= 1);
	CHECK(DerivedArchetypes.Num() >= 1);
	for (CExprArchetypeInstantiation* BaseArchetype : BaseArchetypes)
	{
		CHECK_FALSE(DerivedArchetypes.Contains(BaseArchetype));
	}

	// IdentifierIsOfTypeClass: base_class is referenced as a supertype, a member type and a return type.
	CHECK(TAstMatcher<CExprIdentifierClass, EAstNodeType::Identifier_Class>(
		IdentifierIsOfTypeClass(&BaseClassDef->_Class)).GetList(*Program->_AstProject).Num() >= 1);
}

TEST_CASE_METHOD(CMatcherBaseTest, "VerseMatcher::InvocationPredicates", "[VerseMatcher]")
{
	using namespace uLang;
	uLang::TSRef<uLang::CSemanticProgram> Program = uLang::TSRef<uLang::CSemanticProgram>::New();
	uLang::SBuildResults Result = ParseSnippetMapHelper({{"matcherPredicates.verse", MatcherPredicateFixtureSource}}, Program);
	REQUIRE_FALSE(Result.HasFailure());

	CExprFunctionDefinition* MakeBaseDef =
		TAstMatcher<CExprFunctionDefinition, EAstNodeType::Definition_Function>(HasFuncName("MakeBase")).
		First(*Program->_AstProject);
	REQUIRE(MakeBaseDef);
	CExprFunctionDefinition* MakeIntDef =
		TAstMatcher<CExprFunctionDefinition, EAstNodeType::Definition_Function>(HasFuncName("MakeInt")).
		First(*Program->_AstProject);
	REQUIRE(MakeIntDef);

	CFunction* MakeBaseFunction = &*MakeBaseDef->_Function;
	CFunction* MakeIntFunction = &*MakeIntDef->_Function;

	// UseBases calls MakeBase twice; nothing calls MakeInt.
	CHECK(TAstMatcher<CExprInvocation, EAstNodeType::Invoke_Invocation>(
		CalleeIsFunction(MakeBaseFunction)).GetList(*Program->_AstProject).Num() == 2);
	CHECK(TAstMatcher<CExprInvocation, EAstNodeType::Invoke_Invocation>(
		CalleeIsFunction(MakeIntFunction)).GetList(*Program->_AstProject).IsEmpty());

	// IdentifierIsFunction sees the callee identifier nodes themselves.
	CHECK(TAstMatcher<CExprIdentifierFunction, EAstNodeType::Identifier_Function>(
		IdentifierIsFunction(MakeBaseFunction)).GetList(*Program->_AstProject).Num() == 2);
	CHECK(TAstMatcher<CExprIdentifierFunction, EAstNodeType::Identifier_Function>(
		IdentifierIsFunction(MakeIntFunction)).GetList(*Program->_AstProject).IsEmpty());

	// Reaching the call sites from their enclosing function via a Then chain.
	uLang::TArray<CExprFunctionDefinition*> Callers =
		TAstMatcher<CExprFunctionDefinition, EAstNodeType::Definition_Function>().Then(
		TAstMatcher<CExprInvocation, EAstNodeType::Invoke_Invocation>(CalleeIsFunction(MakeBaseFunction))).
		GetListFirst(*Program->_AstProject);
	REQUIRE(Callers.Num() == 1);
	CHECK(Callers[0]->_Function->GetName().AsString() == "UseBases");
}

TEST_CASE_METHOD(CMatcherBaseTest, "VerseMatcher::ClassHasNameStringTypes", "[VerseMatcher]")
{
	using namespace uLang;
	uLang::TSRef<uLang::CSemanticProgram> Program = uLang::TSRef<uLang::CSemanticProgram>::New();
	uLang::SBuildResults Result = ParseSnippetMapHelper({{"matcherPredicates.verse", MatcherPredicateFixtureSource}}, Program);
	REQUIRE_FALSE(Result.HasFailure());

	CExprClassDefinition* BaseClassDef =
		TAstMatcher<CExprClassDefinition, EAstNodeType::Definition_Class>(ClassHasName("base_class")).
		First(*Program->_AstProject);
	REQUIRE(BaseClassDef);

	// Every spelling of the needle must resolve to the same class.
	const char* NeedleCString = "base_class";
	const CUTF8String NeedleUtf8("base_class");
	const CUTF8StringView NeedleView = NeedleUtf8.ToStringView();

	CHECK(TAstMatcher<CExprClassDefinition, EAstNodeType::Definition_Class>(ClassHasName("base_class")).First(*Program->_AstProject) == BaseClassDef);
	CHECK(TAstMatcher<CExprClassDefinition, EAstNodeType::Definition_Class>(ClassHasName(NeedleCString)).First(*Program->_AstProject) == BaseClassDef);
	CHECK(TAstMatcher<CExprClassDefinition, EAstNodeType::Definition_Class>(ClassHasName(NeedleUtf8)).First(*Program->_AstProject) == BaseClassDef);
	CHECK(TAstMatcher<CExprClassDefinition, EAstNodeType::Definition_Class>(ClassHasName(NeedleView)).First(*Program->_AstProject) == BaseClassDef);

	// A name that is a prefix of a real class must not match it.
	CHECK(TAstMatcher<CExprClassDefinition, EAstNodeType::Definition_Class>(ClassHasName("base")).First(*Program->_AstProject) == nullptr);
	CHECK(TAstMatcher<CExprClassDefinition, EAstNodeType::Definition_Class>(ClassHasName("")).First(*Program->_AstProject) == nullptr);

	// The predicate must own its needle rather than alias the caller's buffer: the buffer below is
	// still alive but its contents are replaced after the predicate is built.
	std::string MutatedNeedle = "base_class";
	TMatchPredicate<CExprClassDefinition> OwnsItsNeedle = ClassHasName(MutatedNeedle.c_str());
	MutatedNeedle.assign("XXXXXXXXXX");
	CHECK(TAstMatcher<CExprClassDefinition, EAstNodeType::Definition_Class>(OwnsItsNeedle).First(*Program->_AstProject) == BaseClassDef);
}

TEST_CASE_METHOD(CMatcherBaseTest, "VerseMatcher::NullArgumentPredicates", "[VerseMatcher]")
{
	using namespace uLang;
	uLang::TSRef<uLang::CSemanticProgram> Program = uLang::TSRef<uLang::CSemanticProgram>::New();
	uLang::SBuildResults Result = ParseSnippetMapHelper({{"matcherPredicates.verse", MatcherPredicateFixtureSource}}, Program);
	REQUIRE_FALSE(Result.HasFailure());

	// First()/First2() return null when nothing matched, so a null subject is a normal way to reach
	// these predicates. Each must simply not match rather than dereference the null.
	CHECK(TAstMatcher<CExprClassDefinition, EAstNodeType::Definition_Class>(
		ClassHasSuperClass(static_cast<const CExprClassDefinition*>(nullptr))).
		GetList(*Program->_AstProject).IsEmpty());

	CHECK(TAstMatcher<CExprClassDefinition, EAstNodeType::Definition_Class>(
		ClassHasAttrib(nullptr)).GetList(*Program->_AstProject).IsEmpty());

	CHECK(TAstMatcher<CExprFunctionDefinition, EAstNodeType::Definition_Function>(
		FuncHasAttrib(nullptr)).GetList(*Program->_AstProject).IsEmpty());

	CHECK(TAstMatcher<CExprFunctionDefinition, EAstNodeType::Definition_Function>(
		FunctionHasReturnType(nullptr)).GetList(*Program->_AstProject).IsEmpty());

	CHECK(TAstMatcher<CExprDataDefinition, EAstNodeType::Definition_Data>(
		DataHasType(nullptr)).GetList(*Program->_AstProject).IsEmpty());

	CHECK(TAstMatcher<CExprInvocation, EAstNodeType::Invoke_Invocation>(
		CalleeIsFunction(nullptr)).GetList(*Program->_AstProject).IsEmpty());

	CHECK(TAstMatcher<CExprIdentifierFunction, EAstNodeType::Identifier_Function>(
		IdentifierIsFunction(nullptr)).GetList(*Program->_AstProject).IsEmpty());

	CHECK(TAstMatcher<CExprIdentifierClass, EAstNodeType::Identifier_Class>(
		IdentifierIsOfTypeClass(nullptr)).GetList(*Program->_AstProject).IsEmpty());

	CHECK(TAstMatcher<CExprArchetypeInstantiation, EAstNodeType::Invoke_ArchetypeInstantiation>(
		ArchetypeIsOfClass(nullptr)).GetList(*Program->_AstProject).IsEmpty());
}

