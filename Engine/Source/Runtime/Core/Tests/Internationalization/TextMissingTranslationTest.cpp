// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "CoreTypes.h"
#include "Containers/UnrealString.h"
#include "CoreGlobals.h"
#include "HAL/IConsoleManager.h"
#include "Internationalization/Culture.h"
#include "Internationalization/Internationalization.h"
#include "Internationalization/PolyglotTextData.h"
#include "Internationalization/Text.h"
#include "Internationalization/TextLocalizationManager.h"
#include "Internationalization/TextLocalizationResource.h"
#include "Misc/ConfigCacheIni.h"
#include "Misc/Guid.h"

#if WITH_TESTS

#include "Tests/TestHarnessAdapter.h"

namespace UE::Text::MissingTranslation::Tests
{
	/** Sets a console variable for the scope of a test, and restores its previous value (at its current priority, so that it's set whatever set it) */
	struct FScopedConsoleVariable
	{
		FScopedConsoleVariable(const TCHAR* InName, const TCHAR* InValue)
			: Variable(IConsoleManager::Get().FindConsoleVariable(InName))
		{
			if (Variable)
			{
				PreviousValue = Variable->GetString();
				Variable->SetWithCurrentPriority(InValue);
			}
		}

		~FScopedConsoleVariable()
		{
			if (Variable)
			{
				Variable->SetWithCurrentPriority(*PreviousValue);
			}
		}

		IConsoleVariable* Variable = nullptr;
		FString PreviousValue;
	};

	static const TCHAR* TestNamespace = TEXT("UE.Text.MissingTranslationTests");
	static const TCHAR* Placeholder = TEXT("FILLER_TEXT");

	/** A key that no localization data has, so that the text has no translation */
	static FString MakeUniqueKey()
	{
		return FGuid::NewGuid().ToString();
	}

	/**
	 * Sets the missing translation placeholder of the game config for the scope of a test (null to remove it), and restores the previous one
	 * (see FTextLocalizationManager::RefreshMissingTranslationPlaceholderConfig)
	 */
	struct FScopedPlaceholderConfig
	{
		explicit FScopedPlaceholderConfig(const TCHAR* InValue)
		{
			if (GConfig)
			{
				bHadPreviousValue = GConfig->GetString(Section, Key, PreviousValue, GGameIni);
				SetValue(InValue);
			}
		}

		~FScopedPlaceholderConfig()
		{
			if (GConfig)
			{
				SetValue(bHadPreviousValue ? *PreviousValue : nullptr);
			}
		}

		static FString MakeValue(const FString& InKey)
		{
			return FString::Printf(TEXT("NSLOCTEXT(\"%s\", \"%s\", \"%s\")"), TestNamespace, *InKey, Placeholder);
		}

		static constexpr const TCHAR* Section = TEXT("Internationalization");
		static constexpr const TCHAR* Key = TEXT("MissingTranslationPlaceholder");
		bool bHadPreviousValue = false;
		FString PreviousValue;

	private:
		static void SetValue(const TCHAR* InValue)
		{
			if (InValue)
			{
				GConfig->SetString(Section, Key, InValue, GGameIni);
			}
			else
			{
				GConfig->RemoveKey(Section, Key, GGameIni);
			}
			FTextLocalizationManager::Get().RefreshMissingTranslationPlaceholderConfig();
		}
	};
}

// Note: Tagged [.] (only run when asked for), as they need the localization manager to be initialized, which it isn't in every test target (eg, FoundationTests)
TEST_CASE_NAMED(FTextMissingTranslationPlaceholderTest, "System::Core::Internationalization::MissingTranslationPlaceholder", "[.][EditorContext][ClientContext][EngineFilter]")
{
	using namespace UE::Text::MissingTranslation::Tests;

	REQUIRE(GConfig != nullptr);
	const FString PlaceholderKey = MakeUniqueKey();
	FScopedConsoleVariable LoadNativeLocalizationData(TEXT("Localization.LoadNativeLocalizationData"), TEXT("0"));
	FScopedPlaceholderConfig MissingTranslationPlaceholder(*FScopedPlaceholderConfig::MakeValue(PlaceholderKey));
	REQUIRE(LoadNativeLocalizationData.Variable != nullptr);

	if (FTextLocalizationManager::ShouldLoadNativeLocalizationData())
	{
		// The editor (outside the game localization preview) ignores both, as authors need the native text: run with -game to test the rest
		CHECK(!FTextLocalizationManager::Get().GetMissingTranslationDisplayString().IsValid());
		const FText Text = FText::AsLocalizable_Advanced(TestNamespace, MakeUniqueKey(), TEXT("Some source text"));
		CHECK(Text.ToString() == TEXT("Some source text"));
		return;
	}

	SECTION("A localized text with no translation shows the placeholder")
	{
		const FText Text = FText::AsLocalizable_Advanced(TestNamespace, MakeUniqueKey(), TEXT("Some source text"));
		CHECK(Text.ToString() == Placeholder);
	}

	SECTION("A localized text with a translation shows it")
	{
		const FString Key = MakeUniqueKey();
		FTextLocalizationResource Resource;
		Resource.AddEntry(TestNamespace, Key, TEXT("Some source text"), TEXT("Some translation"), 0);
		FTextLocalizationManager::Get().UpdateFromLocalizationResource(Resource);

		const FText Text = FText::AsLocalizable_Advanced(TestNamespace, Key, TEXT("Some source text"));
		CHECK(Text.ToString() == TEXT("Some translation"));
	}

	SECTION("An empty text stays empty, and texts that aren't localized are unchanged")
	{
		CHECK(FText::AsLocalizable_Advanced(TestNamespace, MakeUniqueKey(), TEXT("")).ToString().IsEmpty());
		CHECK(FText::AsCultureInvariant(TEXT("Player123")).ToString() == TEXT("Player123"));
		CHECK(FText::FromString(TEXT("Player456")).ToString() == TEXT("Player456"));
	}

	SECTION("The placeholder is localizable: a translated placeholder is shown in the current language")
	{
		FTextLocalizationResource Resource;
		Resource.AddEntry(TestNamespace, PlaceholderKey, Placeholder, TEXT("TRANSLATED_FILLER_TEXT"), 0);
		FTextLocalizationManager::Get().UpdateFromLocalizationResource(Resource);

		const FText Text = FText::AsLocalizable_Advanced(TestNamespace, MakeUniqueKey(), TEXT("Some source text"));
		CHECK(Text.ToString() == TEXT("TRANSLATED_FILLER_TEXT"));
	}

	SECTION("Without a placeholder, a localized text with no translation shows its source text")
	{
		FScopedPlaceholderConfig NoPlaceholder(nullptr);
		const FText Text = FText::AsLocalizable_Advanced(TestNamespace, MakeUniqueKey(), TEXT("Some source text"));
		CHECK(Text.ToString() == TEXT("Some source text"));
	}
}

TEST_CASE_NAMED(FTextMissingTranslationPolyglotTest, "System::Core::Internationalization::MissingTranslationPolyglot", "[.][EditorContext][ClientContext][EngineFilter]")
{
	using namespace UE::Text::MissingTranslation::Tests;

	REQUIRE(GConfig != nullptr);
	FScopedConsoleVariable LoadNativeLocalizationData(TEXT("Localization.LoadNativeLocalizationData"), TEXT("0"));
	FScopedPlaceholderConfig MissingTranslationPlaceholder(*FScopedPlaceholderConfig::MakeValue(MakeUniqueKey()));
	REQUIRE(LoadNativeLocalizationData.Variable != nullptr);

	if (FTextLocalizationManager::ShouldLoadNativeLocalizationData())
	{
		// The editor (outside the game localization preview) ignores both: run with -game to test the rest
		return;
	}

	const FString CurrentLanguage = FInternationalization::Get().GetCurrentLanguage()->GetName();

	// A native culture that isn't one of the current cultures (the current language or a parent of it), whose native string isn't shown
	const TArray<FString> CurrentCultures = FInternationalization::Get().GetPrioritizedCultureNames(CurrentLanguage);
	const FString OtherCulture = !CurrentCultures.Contains(TEXT("en")) ? TEXT("en") : !CurrentCultures.Contains(TEXT("fr")) ? TEXT("fr") : TEXT("de");

	SECTION("Polyglot data with no translation for the current language shows the placeholder, rather than an empty text")
	{
		const FPolyglotTextData PolyglotTextData(ELocalizedTextSourceCategory::Game, TestNamespace, MakeUniqueKey(), TEXT("Native polyglot text"), OtherCulture);
		const FText Text = PolyglotTextData.GetText();
		CHECK(!Text.IsEmpty());
		CHECK(Text.ToString() == Placeholder);
	}

	SECTION("Polyglot data with a translation for the current language shows it")
	{
		FPolyglotTextData PolyglotTextData(ELocalizedTextSourceCategory::Game, TestNamespace, MakeUniqueKey(), TEXT("Native polyglot text"), OtherCulture);
		PolyglotTextData.AddLocalizedString(CurrentLanguage, TEXT("Polyglot translation"));
		CHECK(PolyglotTextData.GetText().ToString() == TEXT("Polyglot translation"));
	}

	SECTION("Polyglot data whose native culture is the current language shows its native string, rather than the placeholder")
	{
		const FPolyglotTextData PolyglotTextData(ELocalizedTextSourceCategory::Game, TestNamespace, MakeUniqueKey(), TEXT("Native polyglot text"), CurrentLanguage);
		CHECK(PolyglotTextData.GetText().ToString() == TEXT("Native polyglot text"));
	}

	SECTION("A minimal patch with no translation keeps no text, as before")
	{
		FPolyglotTextData PolyglotTextData(ELocalizedTextSourceCategory::Game, TestNamespace, MakeUniqueKey(), TEXT("Native polyglot text"), OtherCulture);
		PolyglotTextData.IsMinimalPatch(true);
		CHECK(PolyglotTextData.GetText().IsEmpty());
	}
}

#endif // WITH_TESTS
