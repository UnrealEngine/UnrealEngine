// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#if WITH_LOW_LEVEL_TESTS

#include "PrimitiveUniformShaderParametersBuilder.h"

#include "TestHarness.h"

namespace UE::RenderScene::Tests
{
	static FPrimitiveUniformShaderParametersBuilder MakeIdentityBuilder()
	{
		FPrimitiveUniformShaderParametersBuilder Builder{};
		Builder.Defaults()
			.LocalToWorld(FMatrix::Identity)
			.ActorWorldPosition(FVector::ZeroVector)
			.WorldBounds(FBoxSphereBounds(EForceInit::ForceInit))
			.LocalBounds(FBoxSphereBounds(EForceInit::ForceInit));
		return Builder;
	}
}

TEST_CASE("RenderScene::PrimitiveUniformShaderParameters::Name", "[RenderScene][PrimitiveUniformShaderParameters]")
{
	// Shaders bind the buffer by this name, so it must not change when the struct moves.
	const FShaderParametersMetadata* Metadata = FPrimitiveUniformShaderParameters::FTypeInfo::GetStructMetadata();
	REQUIRE(Metadata != nullptr);
	CHECK(FCString::Strcmp(Metadata->GetShaderVariableName(), TEXT("Primitive")) == 0);
	CHECK(Metadata->GetSize() == sizeof(FPrimitiveUniformShaderParameters));
}

TEST_CASE("RenderScene::PrimitiveUniformShaderParameters::Identity", "[RenderScene][PrimitiveUniformShaderParameters]")
{
	// GIdentityPrimitiveUniformBuffer is filled from these.
	const FPrimitiveUniformShaderParameters Parameters = GetIdentityPrimitiveParameters();
	CHECK(Parameters.LocalToRelativeWorld.Equals(FMatrix44f::Identity));
	CHECK(Parameters.RelativeWorldToLocal.Equals(FMatrix44f::Identity));
	CHECK(Parameters.PositionHigh == FVector3f::ZeroVector);
	CHECK((Parameters.Flags & PRIMITIVE_SCENE_DATA_FLAG_LIGHTING_CHANNEL_0) != 0u);
}

TEST_CASE("RenderScene::PrimitiveUniformShaderParameters::Defaults", "[RenderScene][PrimitiveUniformShaderParameters]")
{
	FPrimitiveUniformShaderParametersBuilder Builder = UE::RenderScene::Tests::MakeIdentityBuilder();
	const FPrimitiveUniformShaderParameters& Parameters = Builder.Build();

	CHECK(Parameters.LocalToRelativeWorld.Equals(FMatrix44f::Identity));
	CHECK(Parameters.RelativeWorldToLocal.Equals(FMatrix44f::Identity));
	CHECK(Parameters.PreviousLocalToRelativeWorld.Equals(FMatrix44f::Identity));
	CHECK(Parameters.WorldToPreviousWorld.Equals(FMatrix44f::Identity));
	CHECK(Parameters.NonUniformScale == FVector4f(1.0f, 1.0f, 1.0f, 1.0f));

	// Flags that Defaults() turns on, and the default lighting channel.
	CHECK((Parameters.Flags & PRIMITIVE_SCENE_DATA_FLAG_CAST_SHADOWS) != 0u);
	CHECK((Parameters.Flags & PRIMITIVE_SCENE_DATA_FLAG_HAS_CAST_CONTACT_SHADOW) != 0u);
	CHECK((Parameters.Flags & PRIMITIVE_SCENE_DATA_FLAG_EVALUATE_WORLD_POSITION_OFFSET) != 0u);
	CHECK((Parameters.Flags & PRIMITIVE_SCENE_DATA_FLAG_LIGHTING_CHANNEL_0) != 0u);
	CHECK((Parameters.Flags & PRIMITIVE_SCENE_DATA_FLAG_LIGHTING_CHANNEL_1) == 0u);

	// Flags that Defaults() turns off.
	CHECK((Parameters.Flags & PRIMITIVE_SCENE_DATA_FLAG_DECAL_RECEIVER) == 0u);
	CHECK((Parameters.Flags & PRIMITIVE_SCENE_DATA_FLAG_HAS_PRIMITIVE_CUSTOM_DATA) == 0u);
	CHECK((Parameters.Flags & PRIMITIVE_SCENE_DATA_FLAG_INSTANCE_DRAW_DISTANCE_CULL) == 0u);
	CHECK((Parameters.Flags & PRIMITIVE_SCENE_DATA_FLAG_DETERMINANT_SIGN) == 0u);

	CHECK((Parameters.VisibilityFlags & PRIMITIVE_VISIBILITY_FLAG_VISIBLE_IN_GAME) != 0u);
	CHECK((Parameters.VisibilityFlags & PRIMITIVE_VISIBILITY_FLAG_VISIBLE_IN_MAIN_PASS) != 0u);
	CHECK((Parameters.VisibilityFlags & PRIMITIVE_VISIBILITY_FLAG_FORCE_HIDDEN) == 0u);

	// Invalid indices; an invalid capture index points at the default cubemap in slot 0.
	CHECK(Parameters.SingleCaptureIndex == 0);
	CHECK(Parameters.PersistentPrimitiveIndex == INDEX_NONE);
	CHECK(Parameters.NaniteResourceID == uint32(INDEX_NONE));
	CHECK(Parameters.CustomPrimitiveData[0] == FVector4f::Zero());
}

TEST_CASE("RenderScene::PrimitiveUniformShaderParameters::CustomPrimitiveData", "[RenderScene][PrimitiveUniformShaderParameters]")
{
	constexpr int32 NumFloats = FCustomPrimitiveDataLimits::NumCustomPrimitiveDataFloats;
	static_assert(NumFloats == FCustomPrimitiveDataLimits::NumCustomPrimitiveDataFloat4s * 4);

	// One float more than fits: the extra one is dropped.
	TArray<float> Data;
	for (int32 Index = 0; Index < NumFloats + 1; ++Index)
	{
		Data.Add(float(Index + 1));
	}

	FPrimitiveUniformShaderParametersBuilder Builder = UE::RenderScene::Tests::MakeIdentityBuilder();
	{
		const FPrimitiveUniformShaderParameters& Parameters = Builder.CustomPrimitiveData(Data).Build();
		CHECK((Parameters.Flags & PRIMITIVE_SCENE_DATA_FLAG_HAS_PRIMITIVE_CUSTOM_DATA) != 0u);
		CHECK(Parameters.CustomPrimitiveData[0] == FVector4f(1.0f, 2.0f, 3.0f, 4.0f));
		CHECK(Parameters.CustomPrimitiveData[FCustomPrimitiveDataLimits::NumCustomPrimitiveDataFloat4s - 1].W == float(NumFloats));
	}

	// Empty data clears it.
	{
		const FPrimitiveUniformShaderParameters& Parameters = Builder.CustomPrimitiveData({}).Build();
		CHECK((Parameters.Flags & PRIMITIVE_SCENE_DATA_FLAG_HAS_PRIMITIVE_CUSTOM_DATA) == 0u);
		CHECK(Parameters.CustomPrimitiveData[0] == FVector4f::Zero());
	}
}

TEST_CASE("RenderScene::PrimitiveUniformShaderParameters::Distances", "[RenderScene][PrimitiveUniformShaderParameters]")
{
	// The builder stores the distances as given (squared); the caller applies the view distance scale.
	FPrimitiveUniformShaderParametersBuilder Builder = UE::RenderScene::Tests::MakeIdentityBuilder();
	const FPrimitiveUniformShaderParameters& Parameters = Builder
		.InstanceDrawDistanceFinal(FVector2f(10.0f, 20.0f))
		.InstanceWorldPositionOffsetDisableDistanceFinal(3.0f)
		.PixelProgrammableDistanceFinal(5.0f)
		.Build();

	CHECK(Parameters.InstanceDrawDistanceMinMaxSquared == FVector2f(100.0f, 400.0f));
	CHECK(Parameters.InstanceWPODisableDistanceSquared == 9.0f);
	CHECK(Parameters.PixelProgrammableDistanceSquared == 25.0f);
	CHECK((Parameters.Flags & PRIMITIVE_SCENE_DATA_FLAG_INSTANCE_DRAW_DISTANCE_CULL) != 0u);
	CHECK((Parameters.Flags & PRIMITIVE_SCENE_DATA_FLAG_WPO_DISABLE_DISTANCE) != 0u);
}

#endif // WITH_LOW_LEVEL_TESTS
