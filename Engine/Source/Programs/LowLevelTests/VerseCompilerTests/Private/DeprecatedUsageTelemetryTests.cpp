// Copyright Epic Games, Inc. All Rights Reserved.

#include "CompilerTestsCommon.h"

#include <catch2/catch_test_macros.hpp>

#include <cstring>
#include <string>

#include "uLang/Common/Text/UTF8String.h"
#include "uLang/Diagnostics/Diagnostics.h"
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

// Resolve-then-split, the pairing every telemetry caller uses.
uLang::EDeprecatedUsageStatus ClassifyAt(
	const uLang::CDefinition& Definition,
	const uLang::CSemanticProgram& Program,
	uint64_t ComparisonFNVersion)
{
	return uLang::ClassifyDeprecatedUsage(uLang::ResolveDeprecatedUsage(Definition, Program), ComparisonFNVersion);
}

// Finds the emitted marker with the given qualified name, or null.
const uLang::SDeprecatedTypeMarker* FindMarker(const uLang::TArray<uLang::SDeprecatedTypeMarker>& Markers, const char* QualifiedName)
{
	for (const uLang::SDeprecatedTypeMarker& Marker : Markers)
	{
		if (strcmp(Marker.QualifiedName.AsCString(), QualifiedName) == 0)
		{
			return &Marker;
		}
	}
	return nullptr;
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

// Several @deprecated markers governing one use at once: a container cutoff earlier than the
// member's own, a member cutoff earlier than the container's, and a member with no cutoff at all.
constexpr const char* NestedCutoffFixtureSource = R"fixture(
@deprecated{Message := "Module going away.", DiscontinuedAtFNVersion := 2000}
outer_module := module:
    @deprecated{Message := "Class going away later.", DiscontinuedAtFNVersion := 3000}
    late_class<public> := class{}

    @deprecated{Message := "Class going away sooner.", DiscontinuedAtFNVersion := 1000}
    early_class<public> := class{}

    @deprecated{Message := "Class with no cutoff of its own."}
    no_cutoff_class<public> := class{}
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
		CHECK(ClassifyAt(*DirectClass, *Program, VerseFN::UploadedAtFNVersion::Primordial) == EDeprecatedUsageStatus::Deprecated);
		CHECK(ClassifyAt(*DirectClass, *Program, Latest) == EDeprecatedUsageStatus::Deprecated);
		CHECK(QualifiedNameOf(*DirectClass) == "/UnrealEngine.com/TestCode/direct_class");
	}

	SECTION("Undecorated definitions classify as None")
	{
		const uLang::CDefinition* PlainClass = FindTypeDefinitionByName(*Program, "plain_class");
		REQUIRE(PlainClass != nullptr);
		CHECK(ClassifyAt(*PlainClass, *Program, Latest) == EDeprecatedUsageStatus::None);
	}

	SECTION("DiscontinuedAtFNVersion splits on >= against the comparison version")
	{
		const uLang::CDefinition* CutoffClass = FindTypeDefinitionByName(*Program, "cutoff_class");
		REQUIRE(CutoffClass != nullptr);
		CHECK(ClassifyAt(*CutoffClass, *Program, 1999) == EDeprecatedUsageStatus::Deprecated);
		CHECK(ClassifyAt(*CutoffClass, *Program, 2000) == EDeprecatedUsageStatus::Discontinued);
		CHECK(ClassifyAt(*CutoffClass, *Program, 2001) == EDeprecatedUsageStatus::Discontinued);
		CHECK(ClassifyAt(*CutoffClass, *Program, Latest) == EDeprecatedUsageStatus::Discontinued);
	}

	SECTION("Types deprecated only via an enclosing @deprecated module classify the same as direct ones")
	{
		const uLang::CDefinition* InnerClass = FindTypeDefinitionByName(*Program, "inner_class");
		REQUIRE(InnerClass != nullptr);
		CHECK(ClassifyAt(*InnerClass, *Program, Latest) == EDeprecatedUsageStatus::Deprecated);
		CHECK(QualifiedNameOf(*InnerClass) == "/UnrealEngine.com/TestCode/old_module/inner_class");

		// Propagation also crosses a nested submodule; the identity keeps every enclosing segment
		// (the whole point of not using the dash-mangled cooked name).
		const uLang::CDefinition* InnermostClass = FindTypeDefinitionByName(*Program, "innermost_class");
		REQUIRE(InnermostClass != nullptr);
		CHECK(ClassifyAt(*InnermostClass, *Program, Latest) == EDeprecatedUsageStatus::Deprecated);
		CHECK(QualifiedNameOf(*InnermostClass) == "/UnrealEngine.com/TestCode/old_module/inner_module/innermost_class");
	}

	SECTION("Enums classify and carry the same identity shape as classes")
	{
		const uLang::CDefinition* OldEnum = FindTypeDefinitionByName(*Program, "old_enum");
		REQUIRE(OldEnum != nullptr);
		CHECK(ClassifyAt(*OldEnum, *Program, Latest) == EDeprecatedUsageStatus::Deprecated);
		CHECK(QualifiedNameOf(*OldEnum) == "/UnrealEngine.com/TestCode/old_enum");
	}

	SECTION("Structs and interfaces classify and carry the same identity shape as classes")
	{
		// Structs are analyzed by a separate branch of AnalyzeMacroCall_Class than classes/interfaces,
		// so cover both kinds explicitly.
		const uLang::CDefinition* OldStruct = FindTypeDefinitionByName(*Program, "old_struct");
		REQUIRE(OldStruct != nullptr);
		CHECK(ClassifyAt(*OldStruct, *Program, Latest) == EDeprecatedUsageStatus::Deprecated);
		CHECK(QualifiedNameOf(*OldStruct) == "/UnrealEngine.com/TestCode/old_struct");

		const uLang::CDefinition* OldInterface = FindTypeDefinitionByName(*Program, "old_interface");
		REQUIRE(OldInterface != nullptr);
		CHECK(ClassifyAt(*OldInterface, *Program, Latest) == EDeprecatedUsageStatus::Deprecated);
		CHECK(QualifiedNameOf(*OldInterface) == "/UnrealEngine.com/TestCode/old_interface");
	}

	SECTION("A parametric class classifies like any other and keeps its own name in the identity")
	{
		const uLang::CDefinition* ParamClass = FindTypeDefinitionByName(*Program, "param_class");
		REQUIRE(ParamClass != nullptr);
		CHECK(ClassifyAt(*ParamClass, *Program, Latest) == EDeprecatedUsageStatus::Deprecated);
		CHECK(QualifiedNameOf(*ParamClass) == "/UnrealEngine.com/TestCode/param_class");
	}
}

TEST_CASE_METHOD(CMatcherBaseTest, "The earliest DiscontinuedAtFNVersion in the chain governs a use", "[DeprecatedUsageTelemetry]")
{
	uLang::TSRef<uLang::CSemanticProgram> Program = uLang::TSRef<uLang::CSemanticProgram>::New();
	uLang::TSPtr<uLang::CDiagnostics> Diagnostics;
	const uLang::SBuildResults Results = BuildPackagesHelper(
		{{"TempPackage", "/UnrealEngine.com/TestCode", uLang::EPackageRole::Source, {{"nested_fixture.verse", NestedCutoffFixtureSource}}}},
		Program, &Diagnostics, VerseFN::UploadedAtFNVersion::Latest, 2500);
	REQUIRE(!Results.HasFailure());
	REQUIRE(Diagnostics.IsValid());

	using uLang::EDeprecatedUsageStatus;

	SECTION("A container cutoff earlier than the member's own is the one that applies")
	{
		const uLang::CDefinition* LateClass = FindTypeDefinitionByName(*Program, "late_class");
		REQUIRE(LateClass != nullptr);
		// Its own cutoff is 3000, the enclosing module's is 2000, so 2500 is already past it.
		CHECK(ClassifyAt(*LateClass, *Program, 2500) == EDeprecatedUsageStatus::Discontinued);
		CHECK(ClassifyAt(*LateClass, *Program, 1999) == EDeprecatedUsageStatus::Deprecated);
	}

	SECTION("A member cutoff earlier than the container's is the one that applies")
	{
		const uLang::CDefinition* EarlyClass = FindTypeDefinitionByName(*Program, "early_class");
		REQUIRE(EarlyClass != nullptr);
		CHECK(ClassifyAt(*EarlyClass, *Program, 1500) == EDeprecatedUsageStatus::Discontinued);
		CHECK(ClassifyAt(*EarlyClass, *Program, 999) == EDeprecatedUsageStatus::Deprecated);
	}

	SECTION("A member with no cutoff of its own takes the container's")
	{
		const uLang::CDefinition* NoCutoffClass = FindTypeDefinitionByName(*Program, "no_cutoff_class");
		REQUIRE(NoCutoffClass != nullptr);
		CHECK(ClassifyAt(*NoCutoffClass, *Program, 2000) == EDeprecatedUsageStatus::Discontinued);
		CHECK(ClassifyAt(*NoCutoffClass, *Program, 1999) == EDeprecatedUsageStatus::Deprecated);
	}

	SECTION("The emitted markers carry the same split")
	{
		const uLang::TArray<uLang::SDeprecatedTypeMarker>& Markers = Diagnostics->GetStatistics().DeprecatedTypeMarkers;
		const uLang::SDeprecatedTypeMarker* Late = FindMarker(Markers, "/UnrealEngine.com/TestCode/outer_module/late_class");
		REQUIRE(Late != nullptr);
		CHECK(Late->bDiscontinued);
	}
}

TEST_CASE_METHOD(CMatcherBaseTest, "Deprecated type markers are emitted during analysis", "[DeprecatedUsageTelemetry]")
{
	uLang::TSRef<uLang::CSemanticProgram> Program = uLang::TSRef<uLang::CSemanticProgram>::New();
	uLang::TSPtr<uLang::CDiagnostics> Diagnostics;
	const uLang::SBuildResults Results = BuildPackagesHelper(
		{{"TempPackage", "/UnrealEngine.com/TestCode", uLang::EPackageRole::Source, {{"deprecated_fixture.verse", DeprecatedFixtureSource}}}},
		Program, &Diagnostics);
	REQUIRE(!Results.HasFailure());
	REQUIRE(Diagnostics.IsValid());

	const uLang::TArray<uLang::SDeprecatedTypeMarker>& Markers = Diagnostics->GetStatistics().DeprecatedTypeMarkers;

	SECTION("Exactly the deprecated types are marked - each kind once, no duplicates, no modules")
	{
		// direct_class, old_struct, old_interface, cutoff_class, old_enum, param_class, and the two
		// module-propagated classes. plain_class is undecorated and modules themselves are never
		// marked (their members are what usage means).
		CHECK(Markers.Num() == 8);
		CHECK(FindMarker(Markers, "/UnrealEngine.com/TestCode/direct_class") != nullptr);
		CHECK(FindMarker(Markers, "/UnrealEngine.com/TestCode/old_struct") != nullptr);
		CHECK(FindMarker(Markers, "/UnrealEngine.com/TestCode/old_interface") != nullptr);
		CHECK(FindMarker(Markers, "/UnrealEngine.com/TestCode/old_enum") != nullptr);
		CHECK(FindMarker(Markers, "/UnrealEngine.com/TestCode/cutoff_class") != nullptr);
		CHECK(FindMarker(Markers, "/UnrealEngine.com/TestCode/param_class") != nullptr);
		CHECK(FindMarker(Markers, "/UnrealEngine.com/TestCode/old_module/inner_class") != nullptr);
		CHECK(FindMarker(Markers, "/UnrealEngine.com/TestCode/old_module/inner_module/innermost_class") != nullptr);
		CHECK(FindMarker(Markers, "/UnrealEngine.com/TestCode/plain_class") == nullptr);
		CHECK(FindMarker(Markers, "/UnrealEngine.com/TestCode/old_module") == nullptr);
	}

	SECTION("Markers carry the naming inputs the consumer joins on")
	{
		const uLang::SDeprecatedTypeMarker* Direct = FindMarker(Markers, "/UnrealEngine.com/TestCode/direct_class");
		REQUIRE(Direct != nullptr);
		CHECK(strcmp(Direct->PackageName.AsCString(), "TempPackage") == 0);
		CHECK(strcmp(Direct->PackageRelativePath.AsCString(), "direct_class") == 0);
		CHECK(!Direct->bDiscontinued);

		// Propagated types keep every enclosing module segment in the package-relative path.
		const uLang::SDeprecatedTypeMarker* Innermost = FindMarker(Markers, "/UnrealEngine.com/TestCode/old_module/inner_module/innermost_class");
		REQUIRE(Innermost != nullptr);
		CHECK(strcmp(Innermost->PackageRelativePath.AsCString(), "old_module/inner_module/innermost_class") == 0);

		// A parametric class collapses to its own name (the parametric-function scope).
		const uLang::SDeprecatedTypeMarker* Param = FindMarker(Markers, "/UnrealEngine.com/TestCode/param_class");
		REQUIRE(Param != nullptr);
		CHECK(strcmp(Param->PackageRelativePath.AsCString(), "param_class") == 0);
	}

	SECTION("The discontinued split follows the build's CurrentFNVersion")
	{
		const uLang::SDeprecatedTypeMarker* Cutoff = FindMarker(Markers, "/UnrealEngine.com/TestCode/cutoff_class");
		REQUIRE(Cutoff != nullptr);
		CHECK(Cutoff->bDiscontinued); // built at Latest, cutoff 2000 reached

		const uLang::SDeprecatedTypeMarker* Direct = FindMarker(Markers, "/UnrealEngine.com/TestCode/direct_class");
		REQUIRE(Direct != nullptr);
		CHECK(!Direct->bDiscontinued); // no cutoff - deprecated only

		// A release below the cutoff leaves the same definition merely deprecated. UploadedAtFNVersion
		// stays at Latest, which is what pins the split to CurrentFNVersion rather than to the package.
		uLang::TSRef<uLang::CSemanticProgram> PinnedProgram = uLang::TSRef<uLang::CSemanticProgram>::New();
		uLang::TSPtr<uLang::CDiagnostics> PinnedDiagnostics;
		const uLang::SBuildResults PinnedResults = BuildPackagesHelper(
			{{"TempPackage", "/UnrealEngine.com/TestCode", uLang::EPackageRole::Source, {{"deprecated_fixture.verse", DeprecatedFixtureSource}}}},
			PinnedProgram, &PinnedDiagnostics, VerseFN::UploadedAtFNVersion::Latest, 1999);
		REQUIRE(!PinnedResults.HasFailure());
		const uLang::SDeprecatedTypeMarker* PinnedCutoff = FindMarker(PinnedDiagnostics->GetStatistics().DeprecatedTypeMarkers, "/UnrealEngine.com/TestCode/cutoff_class");
		REQUIRE(PinnedCutoff != nullptr);
		CHECK(!PinnedCutoff->bDiscontinued);
	}
}

TEST_CASE_METHOD(CMatcherBaseTest, "Compat-constraint packages emit no deprecated type markers", "[DeprecatedUsageTelemetry]")
{
	// The constraint package is a compile-only shadow of a previously published package: same Verse
	// path, previously published attributes. Only the live source package's definition may produce
	// a marker.
	constexpr const char* LiveSource = R"fixture(
@deprecated{Message := "Use replacement_class instead."}
live_class<public> := class{}
)fixture";

	uLang::TSRef<uLang::CSemanticProgram> Program = uLang::TSRef<uLang::CSemanticProgram>::New();
	uLang::TSPtr<uLang::CDiagnostics> Diagnostics;
	const uLang::SBuildResults Results = BuildPackagesHelper(
		{{"LivePackage", "/UnrealEngine.com/TestCode", uLang::EPackageRole::Source, {{"live.verse", LiveSource}}},
		 {"ConstraintPackage", "/UnrealEngine.com/TestCode", uLang::EPackageRole::GeneralCompatConstraint, {{"published.verse", LiveSource}}}},
		Program, &Diagnostics);
	REQUIRE(!Results.HasFailure());

	const uLang::TArray<uLang::SDeprecatedTypeMarker>& Markers = Diagnostics->GetStatistics().DeprecatedTypeMarkers;
	CHECK(Markers.Num() == 1);
	const uLang::SDeprecatedTypeMarker* Marker = FindMarker(Markers, "/UnrealEngine.com/TestCode/live_class");
	REQUIRE(Marker != nullptr);
	CHECK(strcmp(Marker->PackageName.AsCString(), "LivePackage") == 0);
}

TEST_CASE("Deprecated type marker event codec round-trips", "[DeprecatedUsageTelemetry]")
{
	uLang::SDeprecatedTypeMarker Marker{"MyPackage", "old_module/inner_class", "/UnrealEngine.com/TestCode/old_module/inner_class", true, false};
	uLang::TOptional<uLang::SDeprecatedTypeMarker> Parsed = uLang::SDeprecatedTypeMarker::FromEventString(Marker.ToEventString().ToStringView());
	REQUIRE(Parsed.IsSet());
	CHECK(Parsed.GetValue() == Marker);

	Marker.bPackageAllowsNative = false;
	Marker.bDiscontinued = true;
	Parsed = uLang::SDeprecatedTypeMarker::FromEventString(Marker.ToEventString().ToStringView());
	REQUIRE(Parsed.IsSet());
	CHECK(Parsed.GetValue() == Marker);

	// Malformed payloads are rejected, not misparsed: wrong separator counts and non-boolean flags.
	CHECK(!uLang::SDeprecatedTypeMarker::FromEventString("").IsSet());
	CHECK(!uLang::SDeprecatedTypeMarker::FromEventString("a|b|c|1").IsSet());
	CHECK(!uLang::SDeprecatedTypeMarker::FromEventString("a|b|c|1|0|extra").IsSet());
	CHECK(!uLang::SDeprecatedTypeMarker::FromEventString("a|b|c|x|0").IsSet());
	CHECK(!uLang::SDeprecatedTypeMarker::FromEventString("a|b|c|1|2").IsSet());

	// Empty fields survive the round-trip rather than being rejected.
	const uLang::TOptional<uLang::SDeprecatedTypeMarker> Empty = uLang::SDeprecatedTypeMarker::FromEventString("|b|c|0|1");
	REQUIRE(Empty.IsSet());
	CHECK(Empty.GetValue().PackageName.IsEmpty());
	CHECK(Empty.GetValue().bDiscontinued);
}
