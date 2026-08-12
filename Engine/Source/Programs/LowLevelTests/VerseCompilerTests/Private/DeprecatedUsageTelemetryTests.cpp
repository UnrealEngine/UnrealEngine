// Copyright Epic Games, Inc. All Rights Reserved.

#include "CompilerTestsCommon.h"

#include <catch2/catch_test_macros.hpp>

#include <cstring>
#include <string>

#include "uLang/Common/Text/UTF8String.h"
#include "uLang/Semantics/Definition.h"
#include "uLang/Semantics/DeprecatedAttributeUtils.h"
#include "uLang/Semantics/SemanticProgram.h"
#include "uLang/Semantics/SemanticScope.h"
#include "uLang/SourceProject/UploadedAtFNVersion.h"

namespace
{

// Finds a definition by name anywhere in the program by recursing through its logical scopes.
// Any definition that is itself a scope (classes, structs, interfaces, enums, modules, and the
// parametric-type function scopes) is reachable this way, which is all these tests need.
const uLang::CDefinition* FindTypeDefinitionByName(const uLang::CLogicalScope& Root, const char* Name)
{
	const uLang::CDefinition* Found = nullptr;
	Root.IterateRecurseLogicalScopes([&Found, Name](const uLang::CLogicalScope& Scope) -> uLang::EVisitResult
	{
		const uLang::CDefinition* Definition = Scope.ScopeAsDefinition();
		if (Definition && strcmp(Definition->AsNameCString(), Name) == 0)
		{
			Found = Definition;
			return uLang::EVisitResult::Stop;
		}
		return uLang::EVisitResult::Continue;
	});
	return Found;
}

std::string QualifiedNameOf(const uLang::CDefinition& Definition)
{
	return std::string(uLang::MakeQualifiedNameForUsageTelemetry(Definition).AsCString());
}

// Every shape whose telemetry identity must stay stable: direct attribute on each type kind
// (class, struct, interface, enum), propagation via an enclosing @deprecated module, a submodule,
// a parametric class, and a DiscontinuedAtFNVersion cutoff. (Type definitions can only be declared
// in modules - V3502 - so the parametric-function scope is the one non-module enclosing scope a
// type can have.)
constexpr const char* DeprecatedFixtureSource = R"fixture(
@deprecated{Message := "Use replacement_class instead."}
direct_class := class{}

plain_class := class{}

@deprecated{Message := "Use replacement_struct instead."}
old_struct := struct{}

@deprecated{Message := "Use replacement_interface instead."}
old_interface := interface{}

@deprecated{Message := "Going away entirely.", DiscontinuedAtFNVersion := 2000}
cutoff_class := class{}

@deprecated{Message := "Use replacement_module instead."}
old_module := module:
    inner_class<public> := class{}
    inner_module<public> := module:
        innermost_class<public> := class{}

@deprecated{Message := "Use replacement_enum instead."}
old_enum := enum{A, B}

@deprecated{Message := "Use something else instead."}
param_class(t:type) := class{}
)fixture";

} // namespace

TEST_CASE_METHOD(CMatcherBaseTest, "Deprecated usage telemetry classification and identity", "[DeprecatedUsageTelemetry]")
{
	uLang::TSRef<uLang::CSemanticProgram> Program = uLang::TSRef<uLang::CSemanticProgram>::New();
	const uLang::SBuildResults Results = ParseSnippetMapHelper({{"deprecated_fixture.verse", DeprecatedFixtureSource}}, Program);
	REQUIRE(!Results.HasFailure());

	using uLang::EDeprecatedUsageStatus;
	constexpr uint64_t Latest = VerseFN::UploadedAtFNVersion::Latest;

	SECTION("Direct @deprecated classifies as Deprecated at any version")
	{
		const uLang::CDefinition* DirectClass = FindTypeDefinitionByName(*Program, "direct_class");
		REQUIRE(DirectClass != nullptr);
		CHECK(uLang::ClassifyDeprecatedUsageForTelemetry(*DirectClass, *Program, VerseFN::UploadedAtFNVersion::Primordial) == EDeprecatedUsageStatus::Deprecated);
		CHECK(uLang::ClassifyDeprecatedUsageForTelemetry(*DirectClass, *Program, Latest) == EDeprecatedUsageStatus::Deprecated);
		CHECK(QualifiedNameOf(*DirectClass) == "/UnrealEngine.com/TestCode/direct_class");
	}

	SECTION("Undecorated definitions classify as None")
	{
		const uLang::CDefinition* PlainClass = FindTypeDefinitionByName(*Program, "plain_class");
		REQUIRE(PlainClass != nullptr);
		CHECK(uLang::ClassifyDeprecatedUsageForTelemetry(*PlainClass, *Program, Latest) == EDeprecatedUsageStatus::None);
	}

	SECTION("DiscontinuedAtFNVersion splits on >= against UploadedAtFNVersion")
	{
		const uLang::CDefinition* CutoffClass = FindTypeDefinitionByName(*Program, "cutoff_class");
		REQUIRE(CutoffClass != nullptr);
		CHECK(uLang::ClassifyDeprecatedUsageForTelemetry(*CutoffClass, *Program, 1999) == EDeprecatedUsageStatus::Deprecated);
		CHECK(uLang::ClassifyDeprecatedUsageForTelemetry(*CutoffClass, *Program, 2000) == EDeprecatedUsageStatus::Discontinued);
		CHECK(uLang::ClassifyDeprecatedUsageForTelemetry(*CutoffClass, *Program, 2001) == EDeprecatedUsageStatus::Discontinued);
		CHECK(uLang::ClassifyDeprecatedUsageForTelemetry(*CutoffClass, *Program, Latest) == EDeprecatedUsageStatus::Discontinued);
	}

	SECTION("Types deprecated only via an enclosing @deprecated module classify the same as direct ones")
	{
		const uLang::CDefinition* InnerClass = FindTypeDefinitionByName(*Program, "inner_class");
		REQUIRE(InnerClass != nullptr);
		CHECK(uLang::ClassifyDeprecatedUsageForTelemetry(*InnerClass, *Program, Latest) == EDeprecatedUsageStatus::Deprecated);
		CHECK(QualifiedNameOf(*InnerClass) == "/UnrealEngine.com/TestCode/old_module/inner_class");

		// Propagation also crosses a nested submodule; the identity keeps every enclosing segment
		// (the whole point of not using the dash-mangled cooked name).
		const uLang::CDefinition* InnermostClass = FindTypeDefinitionByName(*Program, "innermost_class");
		REQUIRE(InnermostClass != nullptr);
		CHECK(uLang::ClassifyDeprecatedUsageForTelemetry(*InnermostClass, *Program, Latest) == EDeprecatedUsageStatus::Deprecated);
		CHECK(QualifiedNameOf(*InnermostClass) == "/UnrealEngine.com/TestCode/old_module/inner_module/innermost_class");
	}

	SECTION("Enums classify and carry the same identity shape as classes")
	{
		const uLang::CDefinition* OldEnum = FindTypeDefinitionByName(*Program, "old_enum");
		REQUIRE(OldEnum != nullptr);
		CHECK(uLang::ClassifyDeprecatedUsageForTelemetry(*OldEnum, *Program, Latest) == EDeprecatedUsageStatus::Deprecated);
		CHECK(QualifiedNameOf(*OldEnum) == "/UnrealEngine.com/TestCode/old_enum");
	}

	SECTION("Structs and interfaces classify and carry the same identity shape as classes")
	{
		// Structs are analyzed by a separate branch of AnalyzeMacroCall_Class than classes/interfaces,
		// so cover both kinds explicitly.
		const uLang::CDefinition* OldStruct = FindTypeDefinitionByName(*Program, "old_struct");
		REQUIRE(OldStruct != nullptr);
		CHECK(uLang::ClassifyDeprecatedUsageForTelemetry(*OldStruct, *Program, Latest) == EDeprecatedUsageStatus::Deprecated);
		CHECK(QualifiedNameOf(*OldStruct) == "/UnrealEngine.com/TestCode/old_struct");

		const uLang::CDefinition* OldInterface = FindTypeDefinitionByName(*Program, "old_interface");
		REQUIRE(OldInterface != nullptr);
		CHECK(uLang::ClassifyDeprecatedUsageForTelemetry(*OldInterface, *Program, Latest) == EDeprecatedUsageStatus::Deprecated);
		CHECK(QualifiedNameOf(*OldInterface) == "/UnrealEngine.com/TestCode/old_interface");
	}

	SECTION("A parametric class classifies like any other and keeps its own name in the identity")
	{
		const uLang::CDefinition* ParamClass = FindTypeDefinitionByName(*Program, "param_class");
		REQUIRE(ParamClass != nullptr);
		CHECK(uLang::ClassifyDeprecatedUsageForTelemetry(*ParamClass, *Program, Latest) == EDeprecatedUsageStatus::Deprecated);
		CHECK(QualifiedNameOf(*ParamClass) == "/UnrealEngine.com/TestCode/param_class");
	}
}
