// Copyright Epic Games, Inc. All Rights Reserved.

#include "CoreMinimal.h"
#include "TestHarness.h"

#include "Variables/AnimNextSharedVariables.h"
#include "Variables/UAFVariableScope.h"

#include <catch2/catch_test_macros.hpp>

namespace UE::UAF::Tests
{

TEST_CASE("VariableScope::HelperTruthTable", "[UAF][unit][MustPass]")
{
	using namespace UE::UAF;

	SECTION("Input: externally accessible, cross-asset visible")
	{
		REQUIRE(IsExternallyAccessible(EUAFVariableScope::Input));
		REQUIRE(IsCrossAssetVisible(EUAFVariableScope::Input));
	}

	SECTION("Internal: cross-asset visible only")
	{
		REQUIRE_FALSE(IsExternallyAccessible(EUAFVariableScope::Internal));
		REQUIRE(IsCrossAssetVisible(EUAFVariableScope::Internal));
	}

	SECTION("Local: invisible outside the defining asset")
	{
		REQUIRE_FALSE(IsExternallyAccessible(EUAFVariableScope::Local));
		REQUIRE_FALSE(IsCrossAssetVisible(EUAFVariableScope::Local));
	}
}

TEST_CASE("VariableScope::UnknownNameDefaultsToInternal", "[UAF][unit][MustPass]")
{
	// Assets compiled before scope data existed have no entry in VariableScopes;
	// unknown names must resolve to the legacy cross-asset-visible scope.
	UUAFSharedVariables* Asset = NewObject<UUAFSharedVariables>(GetTransientPackage());
	REQUIRE(Asset != nullptr);
	CHECK(Asset->GetVariableScope(TEXT("NonExistentVariable")) == EUAFVariableScope::Internal);
}

} // namespace UE::UAF::Tests
