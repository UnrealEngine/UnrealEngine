// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Misc/AutomationTest.h"

#if WITH_AUTOMATION_TESTS
#include "Colors/VerseColor.h"

#define LOCTEXT_NAMESPACE "ItemizationTests"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FVerseColorNativeTests,
		"Verse.Colors",
		EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::SmokeFilter)
		
		
namespace ColorTestHelpers
{
	void GetVerseColorsFromColor(const FColor& Color, verse::color& OutColor, verse::color_alpha& OutColorAlpha)
	{
		using namespace verse;
		OutColor = Colors::ToColor(Color);
		OutColorAlpha = Colors::ToColorAlpha(Color);
	}
	
	void GetVerseColorsFromLinearColor(const FLinearColor& LinearColor, verse::color& OutColor, verse::color_alpha& OutColorAlpha)
	{
		using namespace verse;
		OutColor = Colors::ToColor(LinearColor);
		OutColorAlpha = Colors::ToColorAlpha(LinearColor);
	}
	
	void GetNativeColorsFromColor(const verse::color& Color, FColor& OutColor, FLinearColor& OutLinearColor)
	{
		using namespace verse;
		OutColor = Colors::ToFColor(Color);
		OutLinearColor = Colors::ToFLinearColor(Color);
	}
	
	void GetNativeColorsFromColorAlpha(const verse::color_alpha& ColorAlpha, FColor& OutColor, FLinearColor& OutLinearColor)
	{
		using namespace verse;
		OutColor = Colors::ToFColor(ColorAlpha);
		OutLinearColor = Colors::ToFLinearColor(ColorAlpha);
	}
	
	constexpr FLinearColor Magenta(1.f,0.f,1.f);
	constexpr FLinearColor Cyan(0.f,1.f,1.f);
	
	constexpr FLinearColor CoolLinearColorA(0.3f,0.2f,0.8f, 0.5f);
	constexpr FLinearColor CoolLinearColorB(0.9f,0.8f,0.3f, 0.4f);
	
	
}

bool FVerseColorNativeTests::RunTest(const FString& Parameters)
{
	using namespace verse;
	using namespace ColorTestHelpers;
	
	color VerseColor = {};
	color_alpha VerseColorAlpha = {};
	FColor Color = {};
	FLinearColor LinearColor = {};
	
	//Test FColor -> verse::color and verse::color_alpha
	GetVerseColorsFromColor(FColor::Red, VerseColor, VerseColorAlpha);
	UTEST_EQUAL("Comparing RGB components for FColor-constructed color and color_alpha structs are equal for Red.", VerseColor, VerseColorAlpha.Color);
	GetVerseColorsFromColor(FColor::Green, VerseColor, VerseColorAlpha);
	UTEST_EQUAL("Comparing RGB components for FColor-constructed color and color_alpha structs for Green.", VerseColor, VerseColorAlpha.Color);
	GetVerseColorsFromColor(FColor::Blue, VerseColor, VerseColorAlpha);
	UTEST_EQUAL("Comparing RGB components for FColor-constructed color and color_alpha structs for Blue.", VerseColor, VerseColorAlpha.Color);
	GetVerseColorsFromColor(FColor::Cyan, VerseColor, VerseColorAlpha);
	UTEST_EQUAL("Comparing RGB components for FColor-constructed color and color_alpha structs for Cyan.", VerseColor, VerseColorAlpha.Color);
	GetVerseColorsFromColor(FColor::Yellow, VerseColor, VerseColorAlpha);
	UTEST_EQUAL("Comparing RGB components for FColor-constructed color and color_alpha structs for Yellow.", VerseColor, VerseColorAlpha.Color);
	GetVerseColorsFromColor(FColor::Magenta, VerseColor, VerseColorAlpha);
	UTEST_EQUAL("Comparing RGB components for FColor-constructed color and color_alpha structs for Magenta.", VerseColor, VerseColorAlpha.Color);
	GetVerseColorsFromColor(FColor::Black, VerseColor, VerseColorAlpha);
	UTEST_EQUAL("Comparing RGB components for FColor-constructed color and color_alpha structs for Black.", VerseColor, VerseColorAlpha.Color);
	UTEST_EQUAL("Checking A component for FColor-constructed color_alpha for Black.", 1.0, VerseColorAlpha.A); //Default for FColor::A is 255 (1.0).
	
	//Test FLinearColor -> verse::color and verse::color_alpha
	GetVerseColorsFromLinearColor(FLinearColor::Red, VerseColor, VerseColorAlpha);
	UTEST_EQUAL("Comparing RGB components for FLinearColor-constructed color and color_alpha structs are equal for Red.", VerseColor, VerseColorAlpha.Color);
	GetVerseColorsFromLinearColor(FLinearColor::Green, VerseColor, VerseColorAlpha);
	UTEST_EQUAL("Comparing RGB components for FLinearColor-constructed color and color_alpha structs for Green.", VerseColor, VerseColorAlpha.Color);
	GetVerseColorsFromLinearColor(FLinearColor::Blue, VerseColor, VerseColorAlpha);
	UTEST_EQUAL("Comparing RGB components for FLinearColor-constructed color and color_alpha structs for Blue.", VerseColor, VerseColorAlpha.Color);
	GetVerseColorsFromLinearColor(ColorTestHelpers::Cyan, VerseColor, VerseColorAlpha);
	UTEST_EQUAL("Comparing RGB components for FLinearColor-constructed color and color_alpha structs for Cyan.", VerseColor, VerseColorAlpha.Color);
	GetVerseColorsFromLinearColor(FLinearColor::Yellow, VerseColor, VerseColorAlpha);
	UTEST_EQUAL("Comparing RGB components for FLinearColor-constructed color and color_alpha structs for Yellow.", VerseColor, VerseColorAlpha.Color);
	GetVerseColorsFromLinearColor(ColorTestHelpers::Magenta, VerseColor, VerseColorAlpha);
	UTEST_EQUAL("Comparing RGB components for FLinearColor-constructed color and color_alpha structs for Magenta.", VerseColor, VerseColorAlpha.Color);
	GetVerseColorsFromLinearColor(FLinearColor::Black, VerseColor, VerseColorAlpha);
	UTEST_EQUAL("Comparing RGB components for FLinearColor-constructed color and color_alpha structs for Black.", VerseColor, VerseColorAlpha.Color);
	UTEST_EQUAL("Checking A component for FLinearColor-constructed color_alpha for Black.", 1.0, VerseColorAlpha.A); //Default for FLinearColor::A is 1.0.

	//Test FLinearColor -> verse::color and verse::color_alpha (but the colors do not have a 1.0 alpha (and are cool)).
	GetVerseColorsFromLinearColor(ColorTestHelpers::CoolLinearColorA, VerseColor, VerseColorAlpha);
	UTEST_EQUAL("Comparing RGB components for FLinearColor-constructed color and color_alpha structs for CoolLinearColorA.", VerseColor, VerseColorAlpha.Color);
	UTEST_EQUAL("Checking A component for FLinearColor-constructed color_alpha for CoolLinearColorA.", ColorTestHelpers::CoolLinearColorA.A, static_cast<float>(VerseColorAlpha.A));
	GetVerseColorsFromLinearColor(ColorTestHelpers::CoolLinearColorB, VerseColor, VerseColorAlpha);
	UTEST_EQUAL("Comparing RGB components for FLinearColor-constructed color and color_alpha structs for CoolLinearColorB.", VerseColor, VerseColorAlpha.Color);
	UTEST_EQUAL("Checking A component for FLinearColor-constructed color_alpha for CoolLinearColorB.", ColorTestHelpers::CoolLinearColorB.A, static_cast<float>(VerseColorAlpha.A));
	
	//Test verse::color -> FColor and FLinearColor
	/* Commented out until SRGB conversion is fixed.
	GetNativeColorsFromColor({1.0, 0.0, 0.0}, Color, LinearColor);
	UTEST_EQUAL("Comparing RGB components for verse::color-constructed FColor and FLinearColor structs are equal for Red.", Color, LinearColor.ToFColor(true));
	UTEST_EQUAL("Checking A component for verse::color-constructed FColor for Red.", Color.A, 255);
	UTEST_EQUAL("Checking A component for verse::color-constructed FLinearColor for Red.", LinearColor.A, 1.f);
	GetNativeColorsFromColor({0.0, 1.0, 0.0}, Color, LinearColor);
	UTEST_EQUAL("Comparing RGB components for verse::color-constructed FColor and FLinearColor structs are equal for Green.", Color, LinearColor.ToFColor(true));
	GetNativeColorsFromColor({0.0, 0.0, 1.0}, Color, LinearColor);
	UTEST_EQUAL("Comparing RGB components for verse::color-constructed FColor and FLinearColor structs are equal for Blue.", Color, LinearColor.ToFColor(true));
	GetNativeColorsFromColor({1.0, 1.0, 1.0}, Color, LinearColor);
	UTEST_EQUAL("Comparing RGB components for verse::color-constructed FColor and FLinearColor structs are equal for White.", Color, LinearColor.ToFColor(true));	
	GetNativeColorsFromColorAlpha({0.5, 0.5, 0.2, 0.75}, Color, LinearColor);
	UTEST_EQUAL("Comparing RGB components for verse::color-constructed FColor and FLinearColor structs are equal for custom color.", Color, LinearColor.ToFColor(true));
	
	//Test verse::color_alpha -> FColor and FLinearColor
	GetNativeColorsFromColorAlpha({1.0, 0.0, 0.0, 1.0}, Color, LinearColor);
	UTEST_EQUAL("Comparing RGB components for verse::color_alpha-constructed FColor and FLinearColor structs are equal for Red.", Color, LinearColor.ToFColor(true));
	UTEST_EQUAL("Checking A component for verse::color_alpha-constructed FColor for Red.", Color.A, 255);
	UTEST_EQUAL("Checking A component for verse::color_alpha-constructed FLinearColor for Red.", LinearColor.A, 1.f);
	GetNativeColorsFromColorAlpha({0.0, 1.0, 0.0, 1.0}, Color, LinearColor);
	UTEST_EQUAL("Comparing RGB components for verse::color_alpha-constructed FColor and FLinearColor structs are equal for Green.", Color, LinearColor.ToFColor(true));
	GetNativeColorsFromColorAlpha({0.0, 0.0, 1.0, 1.0}, Color, LinearColor);
	UTEST_EQUAL("Comparing RGB components for verse::color_alpha-constructed FColor and FLinearColor structs are equal for Blue.", Color, LinearColor.ToFColor(true));
	GetNativeColorsFromColorAlpha({1.0, 1.0, 1.0, 1.0}, Color, LinearColor);
	UTEST_EQUAL("Comparing RGB components for verse::color_alpha-constructed FColor and FLinearColor structs are equal for White.", Color, LinearColor.ToFColor(true));	
	GetNativeColorsFromColorAlpha({0.5, 0.5, 0.2, 0.75}, Color, LinearColor);
	UTEST_EQUAL("Comparing RGB components for verse::color_alpha-constructed FColor and FLinearColor structs are equal for custom color.", Color, LinearColor.ToFColor(true));
	UTEST_EQUAL("Checking A component for verse::color_alpha-constructed FColor for custom color.", Color.A, (uint8)(0.5f + (0.75f * 255.f))); //See FLinearColor::ToFColor and FLinearColor::QuantizeRound.
	UTEST_EQUAL("Checking A component for verse::color_alpha-constructed FLinearColor for custom color.", LinearColor.A, 1.f);
	*/

	return true;
}

#undef  LOCTEXT_NAMESPACE
#endif