// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include <catch2/catch_test_macros.hpp>

#include "CoreMinimal.h"
#include "MatcherTestsCommon.h"
#include "TestHarness.h"
#include "uLang/Common/Text/UTF8String.h"
#include "uLang/Common/Containers/Array.h"
#include "AstMatcher.h"

PRAGMA_DISABLE_EXPERIMENTAL_WARNINGS

TEST_CASE_METHOD(CMatcherBaseTest, "VerseMatcher::AttributeTests", "[VerseMatcher]")
{
	using namespace uLang;
	const uLang::CUTF8String MatchAttrTestsVerseScript = GetResourcePath("testVerseFiles", "matchAttributeTest.verse");

	uLang::TSRef<uLang::CSemanticProgram> Program = uLang::TSRef<uLang::CSemanticProgram>::New();
	uLang::SBuildResults Result = ParseVerseOneFileHelper(MatchAttrTestsVerseScript, Program);
	REQUIRE_FALSE(Result.HasFailure());

	auto TestModuleDef = TAstMatcher<CExprModuleDefinition, EAstNodeType::Definition_Module>(HasModuleName("TestModule")).First(*Program->_AstProject);
	REQUIRE(TestModuleDef);

	CExprClassDefinition* AttributeClass =
		TAstMatcher<CExprClassDefinition, EAstNodeType::Definition_Class>(ClassHasName("my_class_attrib")).
		First(*Program->_AstProject);
	REQUIRE(AttributeClass);

	CExprClassDefinition* UnusedAttributeClass =
		TAstMatcher<CExprClassDefinition, EAstNodeType::Definition_Class>(ClassHasName("unused_attrib")).
		First(*Program->_AstProject);
	REQUIRE(UnusedAttributeClass);

	uLang::TArray<CExprClassDefinition*> ClassList = TAstMatcher<CExprClassDefinition, EAstNodeType::Definition_Class>().GetList(
		*TestModuleDef);
	CHECK(ClassList.Num() == 2);
	CHECK(ClassList.FindByPredicate([](const CExprClassDefinition* ClassDefinition)-> bool{ return ClassDefinition->_Class.GetName().AsString() == "no_attr_class"; }));
	CHECK(ClassList.FindByPredicate([](const CExprClassDefinition* ClassDefinition)-> bool{ return ClassDefinition->_Class.GetName().AsString() == "with_attr_class"; }));

	uLang::TArray<CExprClassDefinition*> ClassList_WithAnyAttribute = TAstMatcher<CExprClassDefinition, EAstNodeType::Definition_Class>(ClassHasAttrib()).GetList(
		*TestModuleDef);
	CHECK(ClassList_WithAnyAttribute.Num() == 1);
	CHECK(ClassList_WithAnyAttribute.FindByPredicate([](const CExprClassDefinition* ClassDefinition)-> bool{ return ClassDefinition->_Class.GetName().AsString() == "with_attr_class"; }));
	
	uLang::TArray<CExprClassDefinition*> ClassList_WithMyAttribute = TAstMatcher<CExprClassDefinition, EAstNodeType::Definition_Class>(ClassHasAttrib(&AttributeClass->_Class)).GetList(
		*TestModuleDef);
	CHECK(ClassList_WithMyAttribute.Num() == 1);
	CHECK(ClassList_WithMyAttribute.FindByPredicate([](const CExprClassDefinition* ClassDefinition)-> bool{ return ClassDefinition->_Class.GetName().AsString() == "with_attr_class"; }));

	uLang::TArray<CExprClassDefinition*> ClassList_WithUnusedAttribute = TAstMatcher<CExprClassDefinition, EAstNodeType::Definition_Class>(ClassHasAttrib(&UnusedAttributeClass->_Class)).GetList(
		*TestModuleDef);
	CHECK(ClassList_WithUnusedAttribute.IsEmpty());
}
