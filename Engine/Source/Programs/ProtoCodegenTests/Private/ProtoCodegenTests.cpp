// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.
//
// Codegen-validation bootstrap. Building this target compiles every generated .pb.cc / .grpc.pb.cc,
// which is the primary validation that protoc-gen-ue handles the synthetic protos. A trivial smoke test
// keeps the Catch2 binary non-empty; type-level checks against the generated API live in
// CodegenV1MessagesTest.cpp and CodegenV2MessagesTest.cpp.

#include "TestCommon/Initialization.h"

#include <catch2/catch_test_macros.hpp>

GROUP_BEFORE_GLOBAL(Catch::DefaultGroup)
{
	UsePlatformFileStubIfRequired();
}

GROUP_AFTER_GLOBAL(Catch::DefaultGroup)
{
	CleanupLocalization();
}

TEST_CASE("ProtoCodegen::Smoke", "[ProtoCodegen][MustPass]")
{
	// The real validation is that this target builds (all generated code compiled).
	CHECK(true);
}
