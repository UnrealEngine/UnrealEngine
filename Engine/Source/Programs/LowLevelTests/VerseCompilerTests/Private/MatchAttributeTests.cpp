// Copyright Epic Games, Inc. All Rights Reserved.

#include <catch2/catch_test_macros.hpp>

#include "CoreMinimal.h"
#include "CompilerTestsCommon.h"
#include "TestHarness.h"
#include "uLang/Common/Text/UTF8String.h"
#include "uLang/Common/Containers/Array.h"
#include "uLang/Semantics/AstMatcher.h"

PRAGMA_DISABLE_EXPERIMENTAL_WARNINGS

TEST_CASE_METHOD(CMatcherBaseTest, "VerseMatcher::AttributeTests", "[VerseMatcher]")
{
	using namespace uLang;
	const uLang::CUTF8String MatchAttrTestsVerseScript = GetResourcePath("singleVerseFiles", "matchAttributeTest.verse");

	uLang::TSRef<uLang::CSemanticProgram> Program = uLang::TSRef<uLang::CSemanticProgram>::New();
	uLang::SBuildResults Result = ParseVerseOneFileHelper(MatchAttrTestsVerseScript, Program);
	REQUIRE_FALSE(Result.HasFailure());

	auto TestModuleDef = AstMatcher<CExprModuleDefinition, EAstNodeType::Definition_Module>(HasModuleName("TestModule")).First(*Program->_AstProject);
	REQUIRE(TestModuleDef);

	CExprClassDefinition* AttributeClass =
		AstMatcher<CExprClassDefinition, EAstNodeType::Definition_Class>(ClassHasName("my_class_attrib")).
		First(*Program->_AstProject);
	REQUIRE(AttributeClass);

	CExprClassDefinition* UnusedAttributeClass =
		AstMatcher<CExprClassDefinition, EAstNodeType::Definition_Class>(ClassHasName("unused_attrib")).
		First(*Program->_AstProject);
	REQUIRE(UnusedAttributeClass);

	uLang::TArray<CExprClassDefinition*> ClassList = AstMatcher<CExprClassDefinition, EAstNodeType::Definition_Class>().GetList(
		*TestModuleDef);
	CHECK(ClassList.Num() == 2);
	CHECK(ClassList.FindByPredicate([](const CExprClassDefinition* ClassDefinition)-> bool{ return ClassDefinition->_Class.GetName().AsString() == "no_attr_class"; }));
	CHECK(ClassList.FindByPredicate([](const CExprClassDefinition* ClassDefinition)-> bool{ return ClassDefinition->_Class.GetName().AsString() == "with_attr_class"; }));

	uLang::TArray<CExprClassDefinition*> ClassList_WithAnyAttribute = AstMatcher<CExprClassDefinition, EAstNodeType::Definition_Class>(ClassHasAttrib()).GetList(
		*TestModuleDef);
	CHECK(ClassList_WithAnyAttribute.Num() == 1);
	CHECK(ClassList_WithAnyAttribute.FindByPredicate([](const CExprClassDefinition* ClassDefinition)-> bool{ return ClassDefinition->_Class.GetName().AsString() == "with_attr_class"; }));
	
	uLang::TArray<CExprClassDefinition*> ClassList_WithMyAttribute = AstMatcher<CExprClassDefinition, EAstNodeType::Definition_Class>(ClassHasAttrib(&AttributeClass->_Class)).GetList(
		*TestModuleDef);
	CHECK(ClassList_WithMyAttribute.Num() == 1);
	CHECK(ClassList_WithMyAttribute.FindByPredicate([](const CExprClassDefinition* ClassDefinition)-> bool{ return ClassDefinition->_Class.GetName().AsString() == "with_attr_class"; }));

	uLang::TArray<CExprClassDefinition*> ClassList_WithUnusedAttribute = AstMatcher<CExprClassDefinition, EAstNodeType::Definition_Class>(ClassHasAttrib(&UnusedAttributeClass->_Class)).GetList(
		*TestModuleDef);
	CHECK(ClassList_WithUnusedAttribute.IsEmpty());
}
