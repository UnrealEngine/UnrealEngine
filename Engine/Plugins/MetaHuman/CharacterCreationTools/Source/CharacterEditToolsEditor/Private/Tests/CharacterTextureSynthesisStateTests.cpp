// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Misc/AutomationTest.h"

#if WITH_DEV_AUTOMATION_TESTS

#include "ImageCore.h"
#include "TextureSynthesis/CharacterTextureSynthesisState.h"

namespace UE::CharacterEditToolsEditor::TextureSynthesisStateTests
{
	const FName NormalOutput(TEXT("Normal"));
	const FSoftObjectPath ModelA(TEXT("/Game/A.A"));
	const FSoftObjectPath ModelB(TEXT("/Game/B.B"));

	FImage MakeImage(uint8 InValue)
	{
		FImage Image(4, 2, ERawImageFormat::BGRA8, EGammaSpace::sRGB);
		FMemory::Memset(Image.RawData.GetData(), InValue, Image.RawData.Num());
		return Image;
	}
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FCharacterTextureSynthesisStateOutputsByNameTest,
	"CharacterCreationTools.TextureSynthesis.StoredOutputsByName",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FCharacterTextureSynthesisStateOutputsByNameTest::RunTest(const FString& Parameters)
{
	using namespace UE::CharacterEditToolsEditor::TextureSynthesisStateTests;
	const FName Albedo(TEXT("Albedo"));

	FCharacterTextureSynthesisState State;
	TestFalse(TEXT("An output without a name is not stored"), State.Store(ModelA, NAME_None, ECharacterTextureOrigin::Synthesized, MakeImage(1), TEXT("Key")));
	TestFalse(TEXT("An output without a model is not stored"), State.Store(FSoftObjectPath(), Albedo, ECharacterTextureOrigin::Synthesized, MakeImage(1), TEXT("Key")));
	TestTrue(TEXT("The state stays empty"), State.IsEmpty());

	TestTrue(TEXT("The albedo stores"), State.Store(ModelA, Albedo, ECharacterTextureOrigin::Synthesized, MakeImage(1), TEXT("AlbedoKey"), TEXT("Model")));
	TestTrue(TEXT("Another output stores next to it"), State.Store(ModelA, NormalOutput, ECharacterTextureOrigin::Synthesized, MakeImage(2), TEXT("NormalKey")));
	TestEqual(TEXT("One entry per output"), State.Textures.Num(), 2);

	const FCharacterTextureEntry* StoredAlbedo = State.Find(ModelA, Albedo, ECharacterTextureOrigin::Synthesized);
	const FCharacterTextureEntry* StoredNormal = State.Find(ModelA, NormalOutput, ECharacterTextureOrigin::Synthesized);
	if (!TestNotNull(TEXT("The albedo is found by name"), StoredAlbedo) || !TestNotNull(TEXT("The other output is found by name"), StoredNormal))
	{
		return false;
	}
	TestEqual(TEXT("The albedo entry records its output"), StoredAlbedo->Output, Albedo);
	TestEqual(TEXT("The albedo entry records its model"), StoredAlbedo->Model, ModelA);
	TestEqual(TEXT("The albedo keeps its key"), StoredAlbedo->SourceKey, FString(TEXT("AlbedoKey")));
	TestEqual(TEXT("The albedo keeps its model version"), StoredAlbedo->ModelVersion, FString(TEXT("Model")));
	TestEqual(TEXT("The other output keeps its key"), StoredNormal->SourceKey, FString(TEXT("NormalKey")));
	TestTrue(TEXT("The key is the model, output and origin"), StoredNormal->GetKey() == MakeTuple(ModelA, NormalOutput, ECharacterTextureOrigin::Synthesized));
	TestNull(TEXT("An output that was not stored is not found"), State.Find(ModelA, FName(TEXT("Cavity")), ECharacterTextureOrigin::Synthesized));

	TestTrue(TEXT("Storing the albedo again replaces it"), State.Store(ModelA, Albedo, ECharacterTextureOrigin::Synthesized, MakeImage(3), TEXT("AlbedoKey2")));
	TestEqual(TEXT("Replacing adds no entry"), State.Textures.Num(), 2);
	TestEqual(TEXT("The replaced albedo has the new key"), State.Find(ModelA, Albedo, ECharacterTextureOrigin::Synthesized)->SourceKey, FString(TEXT("AlbedoKey2")));

	TestTrue(TEXT("A high-resolution albedo stores"), State.Store(ModelA, Albedo, ECharacterTextureOrigin::HighResolution, MakeImage(4), TEXT("AlbedoKey2")));
	TestTrue(TEXT("The best albedo is the high-resolution one"), State.FindBest(ModelA, Albedo) == State.Find(ModelA, Albedo, ECharacterTextureOrigin::HighResolution));
	TestTrue(TEXT("The best other output is its synthesized one"), State.FindBest(ModelA, NormalOutput) == State.Find(ModelA, NormalOutput, ECharacterTextureOrigin::Synthesized));
	const TOptional<FImage> Decoded = State.FindBest(ModelA, Albedo)->DecodeImage();
	TestTrue(TEXT("The high-resolution albedo decodes to its pixels"), Decoded.IsSet() && Decoded->RawData == MakeImage(4).RawData);

	TestEqual(TEXT("Another model has no high-resolution entry to remove"), State.RemoveNonSynthesized(ModelB), 0);
	TestEqual(TEXT("Only the high-resolution entry is not synthesized"), State.RemoveNonSynthesized(ModelA), 1);
	TestTrue(TEXT("The other output is removed by name"), State.Remove(ModelA, NormalOutput, ECharacterTextureOrigin::Synthesized));
	TestFalse(TEXT("Removing it again finds nothing"), State.Remove(ModelA, NormalOutput, ECharacterTextureOrigin::Synthesized));
	TestNotNull(TEXT("The albedo stays"), State.Find(ModelA, Albedo, ECharacterTextureOrigin::Synthesized));
	TestEqual(TEXT("One entry is left"), State.Textures.Num(), 1);
	return true;
}

/**
 * Two models that both make an output of the same name keep one entry each: storing the second model's albedo neither
 * replaces nor is found as the first model's, and removing one leaves the other.
 */
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FCharacterTextureSynthesisStateSameOutputOfTwoModelsTest,
	"CharacterCreationTools.TextureSynthesis.StoredSameOutputOfTwoModels",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FCharacterTextureSynthesisStateSameOutputOfTwoModelsTest::RunTest(const FString& Parameters)
{
	using namespace UE::CharacterEditToolsEditor::TextureSynthesisStateTests;
	const FName Albedo(TEXT("Albedo"));

	FCharacterTextureSynthesisState State;
	TestTrue(TEXT("Model A's albedo stores"), State.Store(ModelA, Albedo, ECharacterTextureOrigin::Synthesized, MakeImage(1), TEXT("KeyA"), TEXT("VersionA")));
	TestTrue(TEXT("Model B's albedo stores"), State.Store(ModelB, Albedo, ECharacterTextureOrigin::Synthesized, MakeImage(2), TEXT("KeyB"), TEXT("VersionB")));
	TestEqual(TEXT("One entry per model"), State.Textures.Num(), 2);

	const FCharacterTextureEntry* OfA = State.FindBest(ModelA, Albedo);
	const FCharacterTextureEntry* OfB = State.FindBest(ModelB, Albedo);
	if (!TestNotNull(TEXT("Model A's albedo is found"), OfA) || !TestNotNull(TEXT("Model B's albedo is found"), OfB))
	{
		return false;
	}
	TestTrue(TEXT("Model A's albedo is its own"), OfA->SourceKey == TEXT("KeyA") && OfA->ModelVersion == TEXT("VersionA") && OfA->Model == ModelA);
	TestTrue(TEXT("Model B's albedo is its own"), OfB->SourceKey == TEXT("KeyB") && OfB->ModelVersion == TEXT("VersionB") && OfB->Model == ModelB);
	TestNull(TEXT("A third model finds no albedo"), State.FindBest(FSoftObjectPath(TEXT("/Game/C.C")), Albedo));

	TestTrue(TEXT("Model B's albedo is replaced"), State.Store(ModelB, Albedo, ECharacterTextureOrigin::Synthesized, MakeImage(3), TEXT("KeyB2")));
	TestEqual(TEXT("Model A's albedo is not replaced"), State.FindBest(ModelA, Albedo)->SourceKey, FString(TEXT("KeyA")));
	TestTrue(TEXT("Model A's albedo is removed"), State.Remove(ModelA, Albedo, ECharacterTextureOrigin::Synthesized));
	TestEqual(TEXT("Model B's albedo stays"), State.FindBest(ModelB, Albedo) ? State.FindBest(ModelB, Albedo)->SourceKey : FString(), FString(TEXT("KeyB2")));
	return true;
}

#endif // WITH_DEV_AUTOMATION_TESTS
