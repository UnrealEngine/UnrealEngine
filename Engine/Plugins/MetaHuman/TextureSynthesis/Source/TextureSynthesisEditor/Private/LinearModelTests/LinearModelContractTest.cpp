// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "LinearModelTests/LinearModelTestUtils.h"

#if WITH_DEV_AUTOMATION_TESTS

#include "LinearModel.h"
#include "ResourceSource.h"
#include "Tests/TextureSynthesisTestModel.h"

namespace UE::TextureSynthesis::LinearModel::Tests
{
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FLinearModelContractTest, "TextureSynthesis.Native.Contract", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FLinearModelContractTest::RunTest(const FString& Parameters)
{
	const TSharedPtr<const IResourceSource> Source = UE::TextureSynthesis::Tests::GetDefaultModelSourceOrSkip(*this);
	if (!Source.IsValid())
	{
		return true;
	}

	FString Error;
	FLinearModel Model;
	const bool bInit = Model.Init(*Source, UE::TextureSynthesis::Tests::BundledLinearModelFolder, Error);
	if (!TestTrue(FString::Printf(TEXT("FLinearModel loads the bundled model: %s"), *Error), bInit))
	{
		return true;
	}
	TestReferenceResult(*this, TEXT("Contract.NumCharacters"), FString::FromInt(Model.GetNumCharacters()));
	TestReferenceResult(*this, TEXT("Contract.Resolution"), FString::FromInt(Model.GetTextureSize()));

	TArray<FColor> Actual;
	Actual.SetNumZeroed(Model.GetTextureSize() * Model.GetTextureSize());
	const bool bSynthesized = Model.SynthesizeAlbedo(0, FVector2f(0.5f, 0.5f), Actual, Error);
	if (!TestTrue(FString::Printf(TEXT("SynthesizeAlbedo(0, (0.5, 0.5)): %s"), *Error), bSynthesized))
	{
		return true;
	}
	TestReferenceResult(*this, TEXT("Contract.Albedo"), HashPixels(Actual));
	return true;
}
}

#endif
