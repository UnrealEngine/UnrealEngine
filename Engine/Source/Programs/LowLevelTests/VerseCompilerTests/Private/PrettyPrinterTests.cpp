// Copyright Epic Games, Inc. All Rights Reserved.

#include <catch2/catch_test_macros.hpp>

#include "CoreMinimal.h"
#include "CompilerTestsCommon.h"
#include "TestHarness.h"
#include "uLang/Common/Text/UTF8String.h"
#include "uLang/Semantics/AstMatcher.h"

PRAGMA_DISABLE_EXPERIMENTAL_WARNINGS

TEST_CASE_METHOD(CMatcherBaseTest, "VstPrettyPrintTest", "")
{
	using namespace uLang;
	const uLang::CUTF8String LocusTestsVerseScript = GetResourcePath("testVerseFiles", "locusTest.verse");

	uLang::TSRef<uLang::CSemanticProgram> OrigProgram = uLang::TSRef<uLang::CSemanticProgram>::New();
	uLang::SBuildResults Result = ParseVerseOneFileHelper(LocusTestsVerseScript, OrigProgram);
	REQUIRE_FALSE(Result.HasFailure());

	CAstPackage* CurrentPackage = TAstMatcher<CAstPackage, EAstNodeType::Context_Package>(PackageHasVersePath(PackageVersePath)).First(
		*OrigProgram->_AstProject);
	Verse::CUTF8String PrintedNode = Verse::PrettyPrintVst(
		Verse::Vst::TNodeRef<Verse::Vst::Node>::MakeSharedFromThis(CurrentPackage->GetMappedVstNode()));


	uLang::TSRef<uLang::CSemanticProgram> PrintProgram = uLang::TSRef<uLang::CSemanticProgram>::New();
	uLang::SBuildResults SecondResult = ParseSnippetMapHelper({{"", PrintedNode}}, PrintProgram);
	REQUIRE_FALSE(SecondResult.HasFailure());
	
	
	CExprClassDefinition* AttributeClass =
		TAstMatcher<CExprClassDefinition, EAstNodeType::Definition_Class>(ClassHasName("my_class_attrib")).
		First(*PrintProgram->_AstProject);
	REQUIRE(AttributeClass);

	
	CExprClassDefinition* PrintBaseClassDefinition =
		TAstMatcher<CExprClassDefinition, EAstNodeType::Definition_Class>(ClassHasName("base_class")).
		First(*PrintProgram->_AstProject);
	REQUIRE(PrintBaseClassDefinition);
	
	CHECK(PrintBaseClassDefinition->_Class.GetName().AsString() == "base_class");

	CExprClassDefinition* PrintDerivedClassDefinition =
		TAstMatcher<CExprClassDefinition, EAstNodeType::Definition_Class>(ClassHasName("derived_class_2")).
		First(*PrintProgram->_AstProject);
	REQUIRE(PrintDerivedClassDefinition);
	
	CHECK(PrintDerivedClassDefinition->_Class.GetName().AsString() == "derived_class_2");
	CHECK(PrintDerivedClassDefinition->_Class.GetSuperClass() == &PrintBaseClassDefinition->_Class);
	CHECK(PrintDerivedClassDefinition->_Class.GetAttributes().HasAttributeClass(&AttributeClass->_Class , *PrintProgram));
}