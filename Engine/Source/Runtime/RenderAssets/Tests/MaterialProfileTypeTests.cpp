// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#if WITH_LOW_LEVEL_TESTS

#include "Materials/MaterialProfileType.h"
#include "TestHarness.h"

namespace UE::RenderAssets::Tests
{

namespace
{
	// Encodes the slot as is, so tests see what the profile type passed in.
	struct FSlotOps final : UE::Materials::IMaterialProfileOps
	{
		virtual float EncodeProfileId(int32 Slot) const override
		{
			return float(Slot);
		}
	};
	const FSlotOps GSlotOps;

	// Profiles are only compared, so any distinct addresses do.
	const int32 GProfileStorage[3] = {};
	const UObject* ProfileA = reinterpret_cast<const UObject*>(&GProfileStorage[0]);
	const UObject* ProfileB = reinterpret_cast<const UObject*>(&GProfileStorage[1]);
	const UObject* ProfileC = reinterpret_cast<const UObject*>(&GProfileStorage[2]);
}

TEST_CASE("RenderAssets::MaterialProfileType::DefaultProfileSlot", "[RenderAssets][MaterialProfileType]")
{
	UE::Materials::FMaterialProfileType Type(&GSlotOps, true);

	CHECK(Type.GetProfile(0) == nullptr);
	CHECK(Type.AllocateSlot(ProfileA) == 1);
	CHECK(Type.AllocateSlot(ProfileB) == 2);
	CHECK(Type.FindSlot(ProfileB) == 2);
	CHECK(Type.GetProfile(1) == ProfileA);

	SECTION("A released slot is reused")
	{
		Type.ReleaseSlot(ProfileA);
		CHECK(Type.FindSlot(ProfileA) == INDEX_NONE);
		CHECK(Type.GetProfile(1) == nullptr);
		CHECK(Type.AllocateSlot(ProfileC) == 1);
	}

	SECTION("A null profile never matches the default slot")
	{
		CHECK(Type.FindSlot(nullptr) == INDEX_NONE);
	}

	SECTION("GetProfileId encodes found, null and unallocated profiles")
	{
		CHECK(Type.GetProfileId(ProfileB) == 2.0f);
		CHECK(Type.GetProfileId(nullptr) == 0.0f);
		CHECK(Type.GetProfileId(ProfileC) == float(INDEX_NONE));
		CHECK(UE::Materials::FMaterialProfileRef{ &Type, ProfileB }.GetProfileId() == 2.0f);
	}
}

TEST_CASE("RenderAssets::MaterialProfileType::NoDefaultProfileSlot", "[RenderAssets][MaterialProfileType]")
{
	UE::Materials::FMaterialProfileType Type;

	CHECK(Type.AllocateSlot(ProfileA) == 0);
	CHECK(Type.AllocateSlot(ProfileB) == 1);
	Type.ReleaseSlot(ProfileA);
	CHECK(Type.FindSlot(nullptr) == INDEX_NONE);
	CHECK(Type.AllocateSlot(ProfileC) == 0);
	CHECK(Type.FindSlot(ProfileB) == 1);
}

TEST_CASE("RenderAssets::MaterialProfileType::UnsetRef", "[RenderAssets][MaterialProfileType]")
{
	CHECK(UE::Materials::FMaterialProfileRef().GetProfileId() == 0.0f);
}

} // namespace UE::RenderAssets::Tests

#endif // WITH_LOW_LEVEL_TESTS
