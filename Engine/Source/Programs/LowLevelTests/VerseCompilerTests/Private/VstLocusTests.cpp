// Copyright Epic Games, Inc. All Rights Reserved.

#include <catch2/catch_test_macros.hpp>

#include "CoreMinimal.h"
#include "CompilerTestsCommon.h"
#include "TestHarness.h"
#include "uLang/Common/Text/UTF8String.h"
#include "uLang/Semantics/AstMatcher.h"

PRAGMA_DISABLE_EXPERIMENTAL_WARNINGS

TEST_CASE_METHOD(CMatcherBaseTest, "VstLocusTest", "")
{
	using namespace uLang;
	const uLang::CUTF8String LocusTestsVerseScript = GetResourcePath("testVerseFiles", "locusTest.verse");

	uLang::TSRef<uLang::CSemanticProgram> Program = uLang::TSRef<uLang::CSemanticProgram>::New();
	uLang::SBuildResults Result = ParseVerseOneFileHelper(LocusTestsVerseScript, Program);
	REQUIRE_FALSE(Result.HasFailure());

	CExprModuleDefinition* TestModuleDef = TAstMatcher<CExprModuleDefinition, EAstNodeType::Definition_Module>(HasModuleName("BaseModule")).First(
		*Program->_AstProject);
	REQUIRE(TestModuleDef);
	CHECK(TestModuleDef->GetMappedVstNode()->Whence() ==  Verse::SLocus{3, 22, 20, 0});

	CExprClassDefinition* AttributeClass =
		TAstMatcher<CExprClassDefinition, EAstNodeType::Definition_Class>(ClassHasName("my_class_attrib")).
		First(*Program->_AstProject);
	REQUIRE(AttributeClass);
	CHECK(AttributeClass->GetMappedVstNode()->Whence() ==  Verse::SLocus{6, 23, 7, 0});
	
	
	auto [FirstDerivedClassDefinition, FirstDerivedClassDeclaration] = TAstMatcher<CExprDefinition, EAstNodeType::Definition>().
	Then(TAstMatcher<CExprClassDefinition, EAstNodeType::Definition_Class>(ClassHasName("derived_class_1"))).
	First2(*Program->_AstProject);
	REQUIRE(FirstDerivedClassDefinition);
	REQUIRE(FirstDerivedClassDeclaration);
	CHECK(FirstDerivedClassDefinition->GetMappedVstNode()->Whence() ==  Verse::SLocus{12, 4, 14, 0});
	CHECK(FirstDerivedClassDeclaration->GetMappedVstNode()->Whence() ==  Verse::SLocus{12, 23, 14, 0});


	auto [SecondDerivedClassDefinition, SecondDerivedClassDeclaration] = TAstMatcher<CExprDefinition, EAstNodeType::Definition>().
	Then(TAstMatcher<CExprClassDefinition, EAstNodeType::Definition_Class>(ClassHasName("derived_class_2"))).
	First2(*Program->_AstProject);
	REQUIRE(SecondDerivedClassDefinition);
	REQUIRE(SecondDerivedClassDeclaration);
	CHECK(SecondDerivedClassDefinition->GetMappedVstNode()->Whence() ==  Verse::SLocus{15, 4, 20, 0});
	CHECK(SecondDerivedClassDeclaration->GetMappedVstNode()->Whence() ==  Verse::SLocus{16, 23, 20, 0});
}