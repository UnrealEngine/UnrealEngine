// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Misc/AutomationTest.h"

#include "Engine/FontFace.h"
#include "Fonts/CompositeFont.h"
#include "UObject/Package.h"
#include "UObject/StrongObjectPtr.h"
#include "UObject/UObjectGlobals.h"

#if WITH_DEV_AUTOMATION_TESTS

// FStandaloneCompositeFont is the FGCObject that keeps the font face assets of a runtime built composite font alive.
// It must report the font faces of every typeface it owns, including the fallback typeface, otherwise a UFontFace only referenced
// by the fallback typeface can be garbage collected while the font is still used for text shaping.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FCompositeFontFallbackTypefaceReferencesTest,
		"System.Engine.UserInterface.CompositeFont.FallbackTypefaceReferencesFontFace",
		EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::EngineFilter)
bool FCompositeFontFallbackTypefaceReferencesTest::RunTest(const FString& Parameters)
{
	TStrongObjectPtr<UFontFace> DefaultFace(NewObject<UFontFace>(GetTransientPackage()));
	TStrongObjectPtr<UFontFace> FallbackFace(NewObject<UFontFace>(GetTransientPackage()));
	TStrongObjectPtr<UFontFace> SubFace(NewObject<UFontFace>(GetTransientPackage()));

	TSharedRef<FStandaloneCompositeFont> CompositeFont = MakeShared<FStandaloneCompositeFont>();
	{
		FTypefaceEntry& Entry = CompositeFont->DefaultTypeface.Fonts.AddDefaulted_GetRef();
		Entry.Name = TEXT("Regular");
		Entry.Font = FFontData(DefaultFace.Get());
	}
	{
		FTypefaceEntry& Entry = CompositeFont->FallbackTypeface.Typeface.Fonts.AddDefaulted_GetRef();
		Entry.Name = TEXT("Regular");
		Entry.Font = FFontData(FallbackFace.Get());
	}
	{
		FCompositeSubFont& SubFont = CompositeFont->SubTypefaces.AddDefaulted_GetRef();
		FTypefaceEntry& Entry = SubFont.Typeface.Fonts.AddDefaulted_GetRef();
		Entry.Name = TEXT("Regular");
		Entry.Font = FFontData(SubFace.Get());
	}

	TArray<UObject*> ReportedObjects;
	{
		FReferenceFinder Collector(ReportedObjects);
		CompositeFont->AddReferencedObjects(Collector);
	}

	TestTrue(TEXT("The default typeface font face is reported to the garbage collector"), ReportedObjects.Contains(DefaultFace.Get()));
	TestTrue(TEXT("The sub typeface font face is reported to the garbage collector"), ReportedObjects.Contains(SubFace.Get()));
	TestTrue(TEXT("The fallback typeface font face is reported to the garbage collector"), ReportedObjects.Contains(FallbackFace.Get()));

	return true;
}

#endif // WITH_DEV_AUTOMATION_TESTS
