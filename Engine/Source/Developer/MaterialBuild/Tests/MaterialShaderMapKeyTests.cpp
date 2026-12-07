// Copyright Epic Games, Inc. All Rights Reserved.

#if WITH_LOW_LEVEL_TESTS && WITH_EDITOR

#include "MaterialKeyGeneratorContext.h"
#include "MaterialShared.h"
#include "Materials/MaterialShaderMapKey.h"
#include "Serialization/CompactBinary.h"
#include "Serialization/CompactBinaryWriter.h"
#include "TestHarness.h"

namespace UE::MaterialBuild::Tests
{

TEST_CASE("MaterialBuild::MaterialShaderMapKey::IRTranslationVersionIsStable", "[MaterialBuild][MaterialShaderMapKey]")
{
	// Part of the key of every shader map MIR translates: a change here invalidates them.
	CHECK(GMaterialIRTranslationDDCVersion == FGuid(0x3CFC6E28, 0x4CA34B7A, 0x96D0779F, 0xF9082C49));
}

TEST_CASE("MaterialBuild::MaterialShaderMapKey::RecordedKeyRoundTrips", "[MaterialBuild][MaterialShaderMapKey]")
{
	// What incremental cooks save of a shader map key and read back, without Engine.
	FMaterialShaderMapId ShaderMapId;
	ShaderMapId.LayoutParams.InitializeForCurrent();
	ShaderMapId.BaseMaterialPathHash = 0x1234;
	ShaderMapId.bUsingNewHLSLGenerator = true;
	FConservativeShaderParameters ShaderParameters;
	ShaderParameters.BlendMode = BLEND_Masked;
	ShaderParameters.bIsTwoSided = true;

	FCbWriter Writer;
	Writer.BeginObject();
	{
		FMaterialKeyGeneratorContext Context(Writer, SP_NumPlatforms);
		Context.RemoveFlags(EMaterialKeyInclude::Globals | EMaterialKeyInclude::UObjectData);
		RecordOrEmitMaterialShaderMapKey(Context, ShaderMapId, ShaderParameters);
	}
	Writer.EndObject();
	const FCbObject Saved = Writer.Save().AsObject();

	FMaterialShaderMapId LoadedId;
	FConservativeShaderParameters LoadedParameters;
	FMaterialKeyGeneratorContext Context(Saved, SP_NumPlatforms);
	Context.RemoveFlags(EMaterialKeyInclude::Globals | EMaterialKeyInclude::UObjectData);
	RecordOrEmitMaterialShaderMapKey(Context, LoadedId, LoadedParameters);

	REQUIRE(!Context.HasLoadError());
	CHECK(LoadedId.LayoutParams == ShaderMapId.LayoutParams);
	CHECK(LoadedId.BaseMaterialPathHash == 0x1234);
	CHECK(LoadedId.bUsingNewHLSLGenerator);
	CHECK(LoadedParameters.BlendMode == BLEND_Masked);
	CHECK(LoadedParameters.bIsTwoSided);
}

} // namespace UE::MaterialBuild::Tests

#endif // WITH_LOW_LEVEL_TESTS && WITH_EDITOR
