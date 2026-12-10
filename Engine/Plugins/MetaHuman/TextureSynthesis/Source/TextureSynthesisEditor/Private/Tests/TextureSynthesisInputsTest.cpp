// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Misc/AutomationTest.h"

#if WITH_DEV_AUTOMATION_TESTS

#include "StylizedTextureSynthesisTypes.h"
#include "TextureModel.h"
#include "TextureSynthesisTestUtils.h"

/**
 * The default colors of FStylizedTextureSynthesisInputs are the colors of the default model's pickers at the middle of
 * the middle slice, the neutral look the struct documents. A new model with other pickers fails this test, and the
 * defaults are updated to its colors.
 */
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FTextureSynthesisInputsDefaultColorsTest, "TextureSynthesis.Inputs.DefaultColors",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FTextureSynthesisInputsDefaultColorsTest::RunTest(const FString& Parameters)
{
	using namespace UE::TextureSynthesis;
	using namespace UE::TextureSynthesis::Tests;

	FTextureModel Model;
	FString Error;
	if (!TestTrueWithError(*this, TEXT("The default model loads"), Model.Load(FString(), Error), Error))
	{
		return false;
	}

	const int32 MiddleSlice = (Model.GetNumPickerSlices() - 1) / 2;
	const FStylizedTextureSynthesisInputs Defaults;
	const TPair<EColorPicker, FColor> Pickers[] = { { EColorPicker::SkinTone, Defaults.SkinColor }, { EColorPicker::LipColor, Defaults.LipColor } };
	for (const TPair<EColorPicker, FColor>& Picker : Pickers)
	{
		FColor Middle = FColor::Black;
		if (TestTrueWithError(*this, TEXT("The picker color at the middle"), Model.GetPickerColor(Picker.Key, MiddleSlice, 0.5, 0.5, Middle, Error), Error))
		{
			TestEqual(FString::Printf(TEXT("The default %s color is the picker's middle color (slice %d)"),
				Picker.Key == EColorPicker::SkinTone ? TEXT("skin") : TEXT("lip"), MiddleSlice), Picker.Value, Middle);
		}
	}
	return true;
}

#endif
