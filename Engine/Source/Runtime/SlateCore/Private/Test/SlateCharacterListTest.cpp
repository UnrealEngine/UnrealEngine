// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Misc/AutomationTest.h"

#if WITH_DEV_AUTOMATION_TESTS && WITH_FREETYPE

#include "Application/SlateApplicationBase.h"
#include "Fonts/CompositeFont.h"
#include "Fonts/FontCache.h"
#include "Fonts/SlateFontInfo.h"
#include "HAL/FileManager.h"
#include "Misc/Paths.h"
#include "Rendering/SlateRenderer.h"

/**
 * FCharacterList::GetKerning(TCHAR, TCHAR) must not read the entry of the first character after looking up the second one:
 * caching a character that is not in the list yet can grow the list's map, which moves (and frees) every entry already in it.
 * Run with -stompmalloc to turn a regression into a crash. Without it, the freed memory usually still holds the old values and the test passes.
 */
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSlateCharacterListKerningWithNewCharacterTest, "Slate.Core.Fonts.CharacterList.KerningWithNewCharacter",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::ClientContext | EAutomationTestFlags::EngineFilter)
bool FSlateCharacterListKerningWithNewCharacterTest::RunTest(const FString& Parameters)
{
	FSlateRenderer* Renderer = FSlateApplicationBase::IsInitialized() ? FSlateApplicationBase::Get().GetRenderer() : nullptr;
	if (!Renderer)
	{
		AddWarning(TEXT("No Slate renderer, no font cache to test."));
		return true;
	}

	const FString FontFilename = FPaths::EngineContentDir() / TEXT("Slate/Fonts/Roboto-Regular.ttf");
	if (!IFileManager::Get().FileExists(*FontFilename))
	{
		AddWarning(FString::Printf(TEXT("Missing test font '%s'."), *FontFilename));
		return true;
	}

	// A composite font of its own, so the character list starts empty and is not shared with any other text.
	TSharedRef<FStandaloneCompositeFont> CompositeFont = MakeShared<FStandaloneCompositeFont>(TEXT("Regular"), FontFilename, EFontHinting::Default, EFontLoadingPolicy::LazyLoad);
	FSlateFontInfo FontInfo(CompositeFont, 12.f);
	// No fallback: characters missing from the font are not looked up in the last resort font, which logs a warning for each of them.
	FontInfo.FontFallback = EFontFallback::FF_NoFallback;
	const EFontFallback MaxFontFallback = FontInfo.FontFallback;

	TSharedRef<FSlateFontCache> FontCache = Renderer->GetFontCache();
	FCharacterList& CharacterList = FontCache->GetCharacterList(FontInfo, 1.f);

	constexpr TCHAR FirstChar = TEXT('A');
	const FCharacterEntry FirstEntry = CharacterList.GetCharacter(FirstChar, MaxFontFallback);
	if (!FirstEntry.Valid)
	{
		// For example when the font face is still loading asynchronously.
		AddWarning(TEXT("The test font could not render its first character."));
		FontCache->FlushCompositeFont(*CompositeFont);
		return true;
	}
	const FCharacterEntry* const FirstEntryAddressBefore = &CharacterList.GetCharacter(FirstChar, MaxFontFallback);

	int32 NumMismatches = 0;
	const auto TestKerningWithNewCharacters = [&](TCHAR FirstSecondChar, TCHAR LastSecondChar)
	{
		for (TCHAR SecondChar = FirstSecondChar; SecondChar <= LastSecondChar; ++SecondChar)
		{
			if (SecondChar == FirstChar)
			{
				continue;
			}

			// SecondChar is not in the list yet, so this call caches it while it holds the entry of FirstChar.
			const int8 Kerning = CharacterList.GetKerning(FirstChar, SecondChar, MaxFontFallback);
			const int8 ExpectedKerning = CharacterList.GetKerning(FirstEntry, CharacterList.GetCharacter(SecondChar, MaxFontFallback));
			if (Kerning != ExpectedKerning)
			{
				++NumMismatches;
			}
		}
	};
	// Printable Basic Latin, Latin-1 Supplement and Latin Extended-A, which the test font covers.
	TestKerningWithNewCharacters(0x21, 0x7E);
	TestKerningWithNewCharacters(0xA1, 0x17F);
	TestEqual(TEXT("Kerning by character matches kerning by entry"), NumMismatches, 0);

	// Make sure the scenario happened: caching the new characters moved the entries that were already in the list.
	const FCharacterEntry* const FirstEntryAddressAfter = &CharacterList.GetCharacter(FirstChar, MaxFontFallback);
	TestTrue(TEXT("Caching new characters moved the existing entries"), FirstEntryAddressAfter != FirstEntryAddressBefore);

	FontCache->FlushCompositeFont(*CompositeFont);
	return true;
}

#endif // WITH_DEV_AUTOMATION_TESTS && WITH_FREETYPE
