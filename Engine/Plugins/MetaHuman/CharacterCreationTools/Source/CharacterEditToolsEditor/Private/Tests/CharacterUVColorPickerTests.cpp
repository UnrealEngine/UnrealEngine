// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Misc/AutomationTest.h"

#if WITH_DEV_AUTOMATION_TESTS && WITH_EDITOR

#include "Engine/Texture2D.h"
#include "Framework/Application/SlateApplication.h"
#include "InputCoreTypes.h"
#include "Input/Events.h"
#include "Layout/Geometry.h"
#include "MaterialEdit/Widgets/SCharacterUVColorPicker.h"
#include "MaterialEdit/Widgets/UVColorSliceValueTypeInterface.h"
#include "RenderCooker/TextureBuildData.h"
#include "Styling/AppStyle.h"
#include "UObject/Package.h"
#include "UObject/StrongObjectPtr.h"

namespace UE::CharacterEditToolsEditor::UVColorPickerTests
{
	/** Whether InRoot or one of its descendants is a widget of type InType. */
	bool HasWidgetOfType(const TSharedRef<SWidget>& InRoot, FName InType)
	{
		if (InRoot->GetType() == InType)
		{
			return true;
		}

		FChildren* Children = InRoot->GetChildren();
		for (int32 Index = 0; Children && Index < Children->Num(); ++Index)
		{
			if (HasWidgetOfType(Children->GetChildAt(Index), InType))
			{
				return true;
			}
		}
		return false;
	}

	/** The widgets under InRoot (itself included) whose type name starts with InTypePrefix and that are not collapsed with any of their parents. */
	int32 CountVisibleWidgetsOfType(const TSharedRef<SWidget>& InRoot, const FString& InTypePrefix)
	{
		if (InRoot->GetVisibility() == EVisibility::Collapsed)
		{
			return 0;
		}

		int32 Count = InRoot->GetType().ToString().StartsWith(InTypePrefix) ? 1 : 0;
		FChildren* Children = InRoot->GetChildren();
		for (int32 Index = 0; Children && Index < Children->Num(); ++Index)
		{
			Count += CountVisibleWidgetsOfType(Children->GetChildAt(Index), InTypePrefix);
		}
		return Count;
	}

	/** A left button press at InLocalPosition of a swatch laid out at InSize from the origin, unscaled. */
	FVector2f PressSwatch(bool bInVIsUp, const FVector2f& InSize, const FVector2f& InLocalPosition, bool& bOutIsDragging)
	{
		FVector2f PickedUV(-1.0f);
		bOutIsDragging = false;
		const TSharedRef<SCharacterUVColorSwatch> Swatch = SNew(SCharacterUVColorSwatch)
			.SwatchSize(InSize)
			.bVIsUp(bInVIsUp)
			.OnUVChanged_Lambda([&PickedUV, &bOutIsDragging](const FVector2f& InUV, bool bInIsDragging)
			{
				PickedUV = InUV;
				bOutIsDragging = bInIsDragging;
			});

		const FGeometry Geometry = FGeometry::MakeRoot(InSize, FSlateLayoutTransform());
		TSet<FKey> PressedButtons;
		PressedButtons.Add(EKeys::LeftMouseButton);
		const FPointerEvent Press(/*InPointerIndex*/ 0u, InLocalPosition, InLocalPosition, PressedButtons, EKeys::LeftMouseButton,
			/*InWheelDelta*/ 0.0f, FModifierKeysState());
		Swatch->OnMouseButtonDown(Geometry, Press);
		return PickedUV;
	}
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FCharacterUVColorPickerSliceValueTest,
	"CharacterCreationTools.UVColorPicker.SliceValue",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FCharacterUVColorPickerSliceValueTest::RunTest(const FString& Parameters)
{
	using UE::CharacterEditToolsEditor::Private::FUVColorSliceValueTypeInterface;

	// 101 slices whose values run from 0 to 1, as a texture synthesis tint runs over its slices.
	constexpr int32 NumSlices = 101;
	FUVColorSliceValueTypeInterface Values(NumSlices, FOnGetUVColorSliceValue::CreateLambda([](int32 InSlice)
	{
		return InSlice / 100.0;
	}));
	TestEqual(TEXT("A slice shows its value"), Values.ToString(37), FString(TEXT("0.37")));
	TestEqual(TEXT("A typed value maps to its slice"), Values.FromString(TEXT("0.37"), 0).Get(INDEX_NONE), 37);
	TestEqual(TEXT("A typed value maps to the nearest slice below"), Values.FromString(TEXT("0.374"), 0).Get(INDEX_NONE), 37);
	TestEqual(TEXT("A typed value maps to the nearest slice above"), Values.FromString(TEXT(" 0.376 "), 0).Get(INDEX_NONE), 38);
	TestEqual(TEXT("A value past the last slice maps to the last"), Values.FromString(TEXT("5"), 0).Get(INDEX_NONE), NumSlices - 1);
	TestEqual(TEXT("A value before the first slice maps to the first"), Values.FromString(TEXT("-2"), 0).Get(INDEX_NONE), 0);

	FUVColorSliceValueTypeInterface NoSlices(0, FOnGetUVColorSliceValue::CreateLambda([](int32 InSlice)
	{
		return static_cast<double>(InSlice);
	}));
	TestFalse(TEXT("Without slices a typed value maps to none"), NoSlices.FromString(TEXT("3"), 0).IsSet());

	// Unbound, the slider shows and parses the index.
	FUVColorSliceValueTypeInterface Indices(NumSlices, FOnGetUVColorSliceValue());
	TestEqual(TEXT("Unbound, a slice shows its index"), Indices.ToString(12), FString(TEXT("12")));
	TestEqual(TEXT("Unbound, a typed index is parsed"), Indices.FromString(TEXT("12"), 0).Get(INDEX_NONE), 12);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FCharacterUVColorPickerVIsUpTest,
	"CharacterCreationTools.UVColorPicker.VIsUpAndInline",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FCharacterUVColorPickerVIsUpTest::RunTest(const FString& Parameters)
{
	using namespace UE::CharacterEditToolsEditor::UVColorPickerTests;

	if (!FSlateApplication::IsInitialized())
	{
		AddInfo(TEXT("Skipped: the picker widgets need Slate"));
		return true;
	}

	// A press is a pick that starts a drag. Texture coordinates grow downward; with bVIsUp, V grows upward.
	const FVector2f Size(100.0f, 50.0f);
	bool bIsDragging = false;
	TestTrue(TEXT("The top edge is V 0 in texture coordinates"), PressSwatch(/*bInVIsUp*/ false, Size, FVector2f(25.0f, 0.0f), bIsDragging).Equals(FVector2f(0.25f, 0.0f)));
	TestTrue(TEXT("A press starts a drag"), bIsDragging);
	TestTrue(TEXT("The top edge is V 1 when V is up"), PressSwatch(/*bInVIsUp*/ true, Size, FVector2f(25.0f, 0.0f), bIsDragging).Equals(FVector2f(0.25f, 1.0f)));
	TestTrue(TEXT("The bottom edge is V 0 when V is up"), PressSwatch(/*bInVIsUp*/ true, Size, FVector2f(100.0f, 50.0f), bIsDragging).Equals(FVector2f(1.0f, 0.0f)));
	TestTrue(TEXT("A press outside is clamped to the swatch"), PressSwatch(/*bInVIsUp*/ true, Size, FVector2f(150.0f, 75.0f), bIsDragging).Equals(FVector2f(1.0f, 0.0f)));
	TestTrue(TEXT("A press in the middle is the middle either way"), PressSwatch(/*bInVIsUp*/ true, Size, FVector2f(50.0f, 25.0f), bIsDragging).Equals(FVector2f(0.5f, 0.5f)));

	// A caller that supplies the colors and the swatch image needs no texture; expanded, the swatch is shown in place.
	FSlateBrush SwatchBrush = *FAppStyle::Get().GetBrush("WhiteBrush");
	const auto MakePicker = [&SwatchBrush](ECharacterUVColorPickerDisplay InDisplay)
	{
		return SNew(SCharacterUVColorPicker)
			.Display(InDisplay)
			.bVIsUp(true)
			.SwatchSize(FVector2f(64.0f))
			.UV(FVector2f(0.5f))
			.SwatchImage(&SwatchBrush)
			.OnSampleColor_Lambda([](const FVector2f& InUV)
			{
				return FLinearColor(InUV.X, InUV.Y, 0.0f);
			});
	};
	const FName SwatchType(TEXT("SCharacterUVColorSwatch"));
	TestTrue(TEXT("An expanded picker shows the swatch in place"), HasWidgetOfType(MakePicker(ECharacterUVColorPickerDisplay::Expanded), SwatchType));
	TestFalse(TEXT("A collapsed picker shows only the color block until clicked"), HasWidgetOfType(MakePicker(ECharacterUVColorPickerDisplay::Collapsed), SwatchType));
	return true;
}

namespace UE::CharacterEditToolsEditor::UVColorPickerTests
{
	/** A 4 x 2 sRGB texture with source data, one color per texel, row by row. */
	UTexture2D* NewTexelTexture(TConstArrayView<FColor> InTexels)
	{
		UTexture2D* Texture = NewObject<UTexture2D>(GetTransientPackage(), NAME_None, RF_Transient);
		Texture->GetPartial<FTextureBuildData>().Source.Init(4, 2, 1, 1, TSF_BGRA8, reinterpret_cast<const uint8*>(InTexels.GetData()));
		Texture->SRGB = true;
		Texture->CompressionSettings = TC_EditorIcon;
		Texture->GetPartial<FTextureBuildData>().MipGenSettings = TMGS_NoMipmaps;
		return Texture;
	}
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FCharacterUVColorPickerDisplayModesTest,
	"CharacterCreationTools.UVColorPicker.DisplayModes",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FCharacterUVColorPickerDisplayModesTest::RunTest(const FString& Parameters)
{
	using namespace UE::CharacterEditToolsEditor::UVColorPickerTests;

	if (!FSlateApplication::IsInitialized())
	{
		AddInfo(TEXT("Skipped: the picker widgets need Slate"));
		return true;
	}

	// The display and the value follow their attributes without the picker being rebuilt, as the panel's view options do.
	ECharacterUVColorPickerDisplay Display = ECharacterUVColorPickerDisplay::Collapsed;
	bool bShowValue = false;
	FSlateBrush SwatchBrush = *FAppStyle::Get().GetBrush("WhiteBrush");
	const TSharedRef<SCharacterUVColorPicker> Picker = SNew(SCharacterUVColorPicker)
		.Display_Lambda([&Display]()
		{
			return Display;
		})
		.bShowValue_Lambda([&bShowValue]()
		{
			return bShowValue;
		})
		.UV(FVector2f(0.5f))
		.SwatchImage(&SwatchBrush)
		.OnSampleColor_Lambda([](const FVector2f&)
		{
			return FLinearColor(FColor(205, 150, 120));
		});
	const FName SwatchType(TEXT("SCharacterUVColorSwatch"));
	const FName ValueBoxType(TEXT("SEditableTextBox"));
	TestFalse(TEXT("Collapsed, there is no swatch in place"), HasWidgetOfType(Picker, SwatchType) || Picker->GetInlineSwatch().IsValid());
	TestFalse(TEXT("The value is hidden"), Picker->IsValueShown());

	Display = ECharacterUVColorPickerDisplay::Expanded;
	Picker->SlatePrepass(1.0f);
	TestEqual(TEXT("The picker follows its display attribute"), Picker->GetDisplay(), ECharacterUVColorPickerDisplay::Expanded);
	TestTrue(TEXT("Expanded after a prepass, the swatch is in place"), HasWidgetOfType(Picker, SwatchType) && Picker->GetInlineSwatch().IsValid());

	bShowValue = true;
	Picker->SlatePrepass(1.0f);
	TestTrue(TEXT("The picker follows its value attribute"), Picker->IsValueShown());
	TestTrue(TEXT("The value boxes are there"), HasWidgetOfType(Picker, ValueBoxType));

	Display = ECharacterUVColorPickerDisplay::Collapsed;
	Picker->SlatePrepass(1.0f);
	TestFalse(TEXT("Collapsed again, the swatch is gone"), HasWidgetOfType(Picker, SwatchType) || Picker->GetInlineSwatch().IsValid());
	TestTrue(TEXT("Collapsed, the value boxes stay beside the color block"), HasWidgetOfType(Picker, ValueBoxType));

	// The U and V sliders follow their attribute too, in place and in the window; the swatch stays to pick by.
	{
		bool bShowUVSliders = true;
		const TSharedRef<SCharacterUVColorPicker> SliderPicker = SNew(SCharacterUVColorPicker)
			.Display(ECharacterUVColorPickerDisplay::Expanded)
			.bShowUVSliders_Lambda([&bShowUVSliders]()
			{
				return bShowUVSliders;
			})
			.UV(FVector2f(0.5f))
			.SwatchImage(&SwatchBrush)
			.OnSampleColor_Lambda([](const FVector2f&)
			{
				return FLinearColor(FColor(205, 150, 120));
			});
		const FString EntryType(TEXT("SNumericEntryBox"));
		SliderPicker->SlatePrepass(1.0f);
		TestTrue(TEXT("The U and V sliders are shown by default"), SliderPicker->AreUVSlidersShown());
		TestEqual(TEXT("The U and V entries are visible"), CountVisibleWidgetsOfType(SliderPicker, EntryType), 2);

		bShowUVSliders = false;
		SliderPicker->SlatePrepass(1.0f);
		TestFalse(TEXT("The picker follows its sliders attribute"), SliderPicker->AreUVSlidersShown());
		TestEqual(TEXT("Hidden, no entry is visible"), CountVisibleWidgetsOfType(SliderPicker, EntryType), 0);
		TestTrue(TEXT("Hidden, the swatch is still in place"), SliderPicker->GetInlineSwatch().IsValid() && HasWidgetOfType(SliderPicker, SwatchType));

		bShowUVSliders = true;
		SliderPicker->SlatePrepass(1.0f);
		TestEqual(TEXT("Shown again, the entries are back"), CountVisibleWidgetsOfType(SliderPicker, EntryType), 2);

		// An unbound attribute leaves them shown.
		const TSharedRef<SCharacterUVColorPicker> DefaultPicker = SNew(SCharacterUVColorPicker)
			.Display(ECharacterUVColorPickerDisplay::Expanded)
			.UV(FVector2f(0.5f))
			.SwatchImage(&SwatchBrush)
			.OnSampleColor_Lambda([](const FVector2f&)
			{
				return FLinearColor(FColor(205, 150, 120));
			});
		DefaultPicker->SlatePrepass(1.0f);
		TestEqual(TEXT("Unset, the entries are visible"), CountVisibleWidgetsOfType(DefaultPicker, EntryType), 2);
	}

	// The U and V entries show the UV to two digits and report their text whenever the UV changes elsewhere; that report
	// is no edit, so the UV is not snapped to the digits shown.
	{
		FVector2f EchoUV(0.5f);
		int32 NumChanges = 0;
		const TSharedRef<SCharacterUVColorPicker> EchoPicker = SNew(SCharacterUVColorPicker)
			.Display(ECharacterUVColorPickerDisplay::Expanded)
			.UV_Lambda([&EchoUV]()
			{
				return EchoUV;
			})
			.SwatchImage(&SwatchBrush)
			.OnSampleColor_Lambda([](const FVector2f&)
			{
				return FLinearColor::White;
			})
			.OnUVChanged_Lambda([&NumChanges](const FVector2f&, bool)
			{
				++NumChanges;
			});
		EchoPicker->SlatePrepass(1.0f);
		EchoUV = FVector2f(0.2537f, 0.6812f);
		EchoPicker->SlatePrepass(1.0f);
		EchoPicker->SlatePrepass(1.0f);
		TestEqual(TEXT("A UV changed elsewhere is not written back by the U and V entries"), NumChanges, 0);
		TestTrue(TEXT("The UV keeps its digits"), EchoUV.Equals(FVector2f(0.2537f, 0.6812f)));
	}

	// A press on the swatch in place picks as a press in the window does: one pick that starts a drag.
	Display = ECharacterUVColorPickerDisplay::Expanded;
	FVector2f PickedUV(-1.0f);
	bool bPickedDragging = false;
	const TSharedRef<SCharacterUVColorPicker> DragPicker = SNew(SCharacterUVColorPicker)
		.Display(ECharacterUVColorPickerDisplay::Expanded)
		.SwatchSize(FVector2f(100.0f, 50.0f))
		.UV(FVector2f(0.5f))
		.SwatchImage(&SwatchBrush)
		.OnSampleColor_Lambda([](const FVector2f&)
		{
			return FLinearColor::White;
		})
		.OnUVChanged_Lambda([&PickedUV, &bPickedDragging](const FVector2f& InUV, bool bInIsDragging)
		{
			PickedUV = InUV;
			bPickedDragging = bInIsDragging;
		});
	const TSharedPtr<SCharacterUVColorSwatch> Swatch = DragPicker->GetInlineSwatch();
	if (TestTrue(TEXT("The expanded picker has its swatch"), Swatch.IsValid()))
	{
		const FGeometry Geometry = FGeometry::MakeRoot(FVector2f(100.0f, 50.0f), FSlateLayoutTransform());
		TSet<FKey> PressedButtons;
		PressedButtons.Add(EKeys::LeftMouseButton);
		const FVector2f Position(75.0f, 10.0f);
		Swatch->OnMouseButtonDown(Geometry, FPointerEvent(0u, Position, Position, PressedButtons, EKeys::LeftMouseButton, 0.0f, FModifierKeysState()));
		TestTrue(TEXT("A press on the swatch in place picks its UV"), PickedUV.Equals(FVector2f(0.75f, 0.2f)));
		TestTrue(TEXT("A press on the swatch in place starts a drag"), bPickedDragging);
	}
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FCharacterUVColorPickerColorValuesTest,
	"CharacterCreationTools.UVColorPicker.ColorValues",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FCharacterUVColorPickerColorValuesTest::RunTest(const FString& Parameters)
{
	using namespace UE::CharacterEditToolsEditor::UVColorPickerTests;

	// The engine's formats: Hex sRGB as FColor::ToHex writes it, a copied FColor and a copied FLinearColor property.
	const FColor Skin(205, 150, 120, 255);
	TestEqual(TEXT("Hex is the engine color picker's Hex sRGB"), SCharacterUVColorPicker::FormatHex(Skin), FString(TEXT("CD9678FF")));
	TestEqual(TEXT("Hex drops alpha"), SCharacterUVColorPicker::FormatHex(FColor(205, 150, 120, 7)), FString(TEXT("CD9678FF")));
	TestEqual(TEXT("R, G, B is 0 to 255"), SCharacterUVColorPicker::FormatRGB(Skin), FString(TEXT("205, 150, 120")));
	const FString CopiedLinearSkin = FLinearColor(Skin).ToString();
	struct FCase
	{
		const TCHAR* Text;
		bool bValid;
		FColor Expected;
	};
	const FCase Cases[] =
	{
		{ TEXT("CD9678FF"), true, Skin },
		{ TEXT("#cd9678"), true, Skin },
		{ TEXT("  CD9678  "), true, Skin },
		{ TEXT("#CD967800"), true, Skin },
		{ TEXT("#fa0"), true, FColor(255, 170, 0) },
		{ TEXT("205, 150, 120"), true, Skin },
		{ TEXT("205 150 120"), true, Skin },
		{ TEXT("205,150,120,10"), true, Skin },
		{ TEXT("(B=120,G=150,R=205,A=255)"), true, Skin },
		{ *CopiedLinearSkin, true, Skin },
		{ TEXT(""), false, FColor() },
		{ TEXT("hello"), false, FColor() },
		{ TEXT("#GG9678"), false, FColor() },
		{ TEXT("CD967"), false, FColor() },
		{ TEXT("256, 0, 0"), false, FColor() },
		{ TEXT("-1, 0, 0"), false, FColor() },
		{ TEXT("0.5, 0.5, 0.5"), false, FColor() },
	};
	for (const FCase& Case : Cases)
	{
		FColor Parsed(1, 2, 3, 4);
		const bool bParsed = SCharacterUVColorPicker::ParseColorValue(Case.Text, Parsed);
		TestEqual(FString::Printf(TEXT("'%s' is %s"), Case.Text, Case.bValid ? TEXT("a color") : TEXT("not a color")), bParsed, Case.bValid);
		if (Case.bValid && bParsed)
		{
			TestTrue(FString::Printf(TEXT("'%s' is %s (read %s)"), Case.Text, *Case.Expected.ToString(), *Parsed.ToString()),
				Parsed.R == Case.Expected.R && Parsed.G == Case.Expected.G && Parsed.B == Case.Expected.B && Parsed.A == 255);
		}
	}

	if (!FSlateApplication::IsInitialized())
	{
		AddInfo(TEXT("Skipped the widget part: the picker widgets need Slate"));
		return true;
	}

	// The shown value is the color block's: the encoded sRGB bytes of the color sampled at the UV, exactly.
	FSlateBrush SwatchBrush = *FAppStyle::Get().GetBrush("WhiteBrush");
	TArray<FColor> Entered;
	const TSharedRef<SCharacterUVColorPicker> Picker = SNew(SCharacterUVColorPicker)
		.UV(FVector2f(0.5f))
		.SwatchImage(&SwatchBrush)
		.OnSampleColor_Lambda([&Skin](const FVector2f&)
		{
			return FLinearColor(Skin);
		})
		.OnColorValueEntered_Lambda([&Entered](const FColor& InColor)
		{
			Entered.Add(InColor);
			return true;
		});
	TestTrue(TEXT("The value is the shown color"), Picker->GetColorValue() == Skin);
	TestEqual(TEXT("The hex text is the shown color's"), Picker->GetHexText().ToString(), FString(TEXT("CD9678FF")));
	TestEqual(TEXT("The R, G, B text is the shown color's"), Picker->GetRGBText().ToString(), FString(TEXT("205, 150, 120")));
	TestTrue(TEXT("A pasted value goes to the caller"), Picker->PasteColorValue(TEXT("#102030")) && Entered.Num() == 1 && Entered[0] == FColor(16, 32, 48, 255));
	AddExpectedMessage(TEXT("is not a color value"), EAutomationExpectedMessageFlags::Contains, 1);
	TestFalse(TEXT("Text that is not a color changes nothing"), Picker->PasteColorValue(TEXT("not a color")));
	TestEqual(TEXT("Text that is not a color does not reach the caller"), Entered.Num(), 1);

	// Without the caller's colors, a value moves the UV to the texture's nearest texel, in one committed change.
	const FColor Texels[8] =
	{
		FColor(255, 0, 0), FColor(0, 255, 0), FColor(0, 0, 255), FColor(255, 255, 0),
		FColor(0, 255, 255), FColor(255, 0, 255), FColor(128, 128, 128), FColor(20, 20, 20),
	};
	TStrongObjectPtr<UTexture2D> Texture(NewTexelTexture(Texels));
	FVector2f UV(0.0f);
	TArray<bool> Dragging;
	const TSharedRef<SCharacterUVColorPicker> TexturePicker = SNew(SCharacterUVColorPicker)
		.ColorPickerTexture(Texture.Get())
		.UV_Lambda([&UV]()
		{
			return UV;
		})
		.OnUVChanged_Lambda([&UV, &Dragging](const FVector2f& InUV, bool bInIsDragging)
		{
			UV = InUV;
			Dragging.Add(bInIsDragging);
		});
	TestTrue(TEXT("The texture picker shows its first texel"), TexturePicker->GetColorValue() == Texels[0]);
	TestTrue(TEXT("An exact texel color is found"), TexturePicker->SetColorValue(FColor(128, 128, 128)));
	TestTrue(FString::Printf(TEXT("The UV moves to that texel (%s)"), *UV.ToString()), UV.Equals(FVector2f(2.0f / 3.0f, 1.0f)));
	TestTrue(TEXT("The move is one committed change"), Dragging.Num() == 1 && !Dragging[0]);
	TestTrue(TEXT("The picker shows the texel's color"), TexturePicker->GetColorValue() == Texels[6]);
	TestTrue(TEXT("A color the texture lacks goes to the nearest texel"), TexturePicker->PasteColorValue(TEXT("240, 230, 30")));
	TestTrue(FString::Printf(TEXT("The nearest texel is the yellow one (%s)"), *UV.ToString()), UV.Equals(FVector2f(1.0f, 0.0f)));
	TestEqual(TEXT("The shown hex is the nearest texel's"), TexturePicker->GetHexText().ToString(), FString(TEXT("FFFF00FF")));
	return true;
}

#endif
