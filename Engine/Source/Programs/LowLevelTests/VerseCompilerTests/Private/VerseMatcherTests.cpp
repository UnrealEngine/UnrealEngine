// Copyright Epic Games, Inc. All Rights Reserved.

#include <catch2/catch_test_macros.hpp>

#include "CoreMinimal.h"
#include "CompilerTestsCommon.h"
#include "TestHarness.h"
#include "uLang/Common/Text/UTF8String.h"
#include "uLang/Common/Containers/Array.h"
#include "uLang/Semantics/AstMatcher.h"

PRAGMA_DISABLE_EXPERIMENTAL_WARNINGS

TEST_CASE_METHOD(CMatcherBaseTest, "VerseMatcher::basicClass", "[VerseMatcher]")
{
	using namespace uLang;
	const uLang::CUTF8String MatcherTestsVerseScript = GetResourcePath("singleVerseFiles", "matcherTest.verse");

	uLang::TSRef<uLang::CSemanticProgram> Program = uLang::TSRef<uLang::CSemanticProgram>::New();
	uLang::SBuildResults Result = ParseVerseOneFileHelper(MatcherTestsVerseScript, Program);
	REQUIRE_FALSE(Result.HasFailure());

	uLang::TArray<CExprClassDefinition*> ClassList = AstMatcher<CExprClassDefinition, EAstNodeType::Definition_Class>().GetList(
		*Program->_AstProject);
	CHECK(ClassList.Num() == 3);
	CHECK(ClassList.FindByPredicate([](const CExprClassDefinition* ClassDefinition)-> bool{ return ClassDefinition->_Class.GetName().AsString() == "base_class"; }));
	CHECK(ClassList.FindByPredicate([](const CExprClassDefinition* ClassDefinition)-> bool{ return ClassDefinition->_Class.GetName().AsString() == "derived_class_1"; }));
	CHECK(ClassList.FindByPredicate([](const CExprClassDefinition* ClassDefinition)-> bool{ return ClassDefinition->_Class.GetName().AsString() == "derived_class_2"; }));
}

TEST_CASE_METHOD(CMatcherBaseTest, "VerseMatcher::BySuperClass", "[VerseMatcher]")
{
	using namespace uLang;
	const uLang::CUTF8String MatcherTestsVerseScript = GetResourcePath("singleVerseFiles", "matcherTest.verse");
	
	uLang::TSRef<uLang::CSemanticProgram> Program = uLang::TSRef<uLang::CSemanticProgram>::New();
	uLang::SBuildResults Result = ParseVerseOneFileHelper(MatcherTestsVerseScript, Program);
	REQUIRE_FALSE(Result.HasFailure());

	CExprClassDefinition* BaseClassDefinition =
	AstMatcher<CExprClassDefinition, EAstNodeType::Definition_Class>(ClassHasName("base_class")).
	First(*Program->_AstProject);
	REQUIRE(BaseClassDefinition);
	CHECK(BaseClassDefinition->_Class.GetName().AsString() == "base_class");

	uLang::TArray<CExprClassDefinition*> ClassList = AstMatcher<CExprClassDefinition, EAstNodeType::Definition_Class>(ClassHasSuperClass(BaseClassDefinition)).GetList(
	*Program->_AstProject);
	CHECK(ClassList.Num() == 2);
	CHECK(ClassList.FindByPredicate([](const CExprClassDefinition* ClassDefinition)-> bool{ return ClassDefinition->_Class.GetName().AsString() == "derived_class_1"; }));
	CHECK(ClassList.FindByPredicate([](const CExprClassDefinition* ClassDefinition)-> bool{ return ClassDefinition->_Class.GetName().AsString() == "derived_class_2"; }));
}

TEST_CASE_METHOD(CMatcherBaseTest, "VerseMatcher::multiFile", "[VerseMatcher]")
{
	using namespace uLang;
	const uLang::CUTF8String Module1VerseScript = GetResourcePath("singleVerseFiles", "matcherTestModule1.verse");
	const uLang::CUTF8String Module2VerseScript = GetResourcePath("singleVerseFiles", "matcherTestModule2.verse");

	uLang::TSRef<uLang::CSemanticProgram> Program = uLang::TSRef<uLang::CSemanticProgram>::New();
	uLang::SBuildResults Result = ParseVerseFilesHelper({Module1VerseScript, Module2VerseScript}, Program);
	REQUIRE_FALSE(Result.HasFailure());

	uLang::TArray<CExprClassDefinition*> ClassList = AstMatcher<CExprClassDefinition, EAstNodeType::Definition_Class>().GetList(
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
	const uLang::CUTF8String Module1VerseScript = GetResourcePath("singleVerseFiles", "matcherTestModule1.verse");
	const uLang::CUTF8String Module2VerseScript = GetResourcePath("singleVerseFiles", "matcherTestModule2.verse");

	uLang::TSRef<uLang::CSemanticProgram> Program = uLang::TSRef<uLang::CSemanticProgram>::New();
	uLang::SBuildResults Result = ParseVerseFilesHelper({Module1VerseScript, Module2VerseScript}, Program);
	REQUIRE_FALSE(Result.HasFailure());

	CExprClassDefinition* Module1BaseClass = AstMatcher<CExprModuleDefinition, EAstNodeType::Definition_Module>(HasModuleName("BaseModule1")).Then(
	AstMatcher<CExprClassDefinition, EAstNodeType::Definition_Class>(ClassHasName("base_class"))).First(*Program->_AstProject);
	REQUIRE(Module1BaseClass);

	uLang::TArray<CExprClassDefinition*> ClassList = AstMatcher<CExprClassDefinition, EAstNodeType::Definition_Class>(ClassHasSuperClass(Module1BaseClass)).GetList(
	*Program->_AstProject);
	CHECK(ClassList.Num() == 2);
	CHECK(ClassList.FindByPredicate([](const CExprClassDefinition* ClassDefinition)-> bool{ return ClassDefinition->_Class.GetName().AsString() == "derived_class_1_1"; }));
	CHECK(ClassList.FindByPredicate([](const CExprClassDefinition* ClassDefinition)-> bool{ return ClassDefinition->_Class.GetName().AsString() == "derived_class_2_1"; }));
}





