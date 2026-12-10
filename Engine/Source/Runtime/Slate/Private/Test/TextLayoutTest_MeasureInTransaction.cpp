// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "AutoRTFM.h"
#include "Fonts/CompositeFont.h"
#include "Fonts/FontCache.h"
#include "Fonts/FontMeasure.h"
#include "Framework/Application/SlateApplication.h"
#include "HAL/IConsoleManager.h"
#include "Misc/AutomationTest.h"
#include "Misc/OutputDeviceRedirector.h"
#include "Rendering/SlateRenderer.h"
#include "SlateGlobals.h"
#include "Styling/CoreStyle.h"
#include "Widgets/Text/SRichTextBlock.h"
#include "Widgets/Text/STextBlock.h"

#include <limits>

#if WITH_DEV_AUTOMATION_TESTS

namespace UE::SlateCore::Tests::Private::MeasureInTransaction
{
	/** A text block to measure: the text, its shaping, its wrapping and its justification */
	struct FTextCase
	{
		FString Name;
		FString Text;
		ETextShapingMethod ShapingMethod = ETextShapingMethod::Auto;
		float WrapTextAt = 0.0f;
		ETextJustify::Type Justification = ETextJustify::Left;
		/** Rich text parses its markup with Core's ICU regex, and is the only text block with a justification method */
		bool bRichText = false;
		ETextJustifyMethod JustificationMethod = ETextJustifyMethod::InterWord;
	};

	static const FString LatinText = TEXT("Measured in a transaction");
	/** Arabic, which only the HarfBuzz path shapes, and which reads right to left */
	static const FString ArabicText = TEXT("مرحبا بالعالم");
	/** Devanagari, whose conjuncts need the HarfBuzz path */
	static const FString DevanagariText = TEXT("नमस्ते दुनिया");
	/** Hebrew with a number, so the bidi pass splits the line into runs of both directions */
	static const FString HebrewText = TEXT("שלום 123 עולם Hello שלום");
	/** Japanese without word separators, which justification stretches between ideographs */
	static const FString JapaneseText = TEXT("日本語の文章は単語の間に空白を入れずに書かれるので両端揃えでは文字の間に余白を入れます。");
	static const FString WrappedLatinText = TEXT("The quick brown fox jumps over the lazy dog while the cat watches from the window.");
	/** Markup with elements, attributes and escape sequences, which the rich text parser matches with regexes */
	static const FString MarkupText = TEXT("Plain <Bold>marked</> text &amp; more <a id=\"link\" href=\"x\">a link</> &lt;end&gt;");

	static TArray<FTextCase> MakeTextCases()
	{
		const ETextShapingMethod Auto = ETextShapingMethod::Auto;
		const ETextShapingMethod Full = ETextShapingMethod::FullShaping;
		const ETextJustify::Type Justify = ETextJustify::Justify;
		return {
			{ TEXT("Latin"), LatinText },
			{ TEXT("Wrapped"), WrappedLatinText, Auto, 150.0f },
			{ TEXT("MultiLine"), TEXT("First line\nSecond line\nThird line") },
			{ TEXT("ArabicFullShaping"), ArabicText, Full },
			{ TEXT("DevanagariFullShaping"), DevanagariText, Full },
			{ TEXT("LatinFullShaping"), LatinText, Full },
			{ TEXT("LatinKerningOnly"), TEXT("AVATAR WAVE Tokyo"), ETextShapingMethod::KerningOnly },
			{ TEXT("RightToLeft"), HebrewText },
			{ TEXT("RightToLeftWrapped"), HebrewText + TEXT(" ") + HebrewText, Auto, 120.0f },
			{ TEXT("Justified"), WrappedLatinText, Auto, 150.0f, Justify },
			{ TEXT("RichText"), MarkupText, Auto, 0.0f, ETextJustify::Left, true },
			{ TEXT("RichTextWrapped"), MarkupText + TEXT(" ") + HebrewText, Auto, 150.0f, ETextJustify::Left, true },
			// InterCharacter and Auto classify the characters of the stretched lines with ICU (ideographic, cursive)
			{ TEXT("RichTextJustifiedInterCharacterArabic"), ArabicText + TEXT(" ") + ArabicText + TEXT(" ") + ArabicText, Full, 120.0f, Justify, true, ETextJustifyMethod::InterCharacter },
			{ TEXT("RichTextJustifiedInterCharacterLatin"), WrappedLatinText, Auto, 150.0f, Justify, true, ETextJustifyMethod::InterCharacter },
			{ TEXT("RichTextJustifiedAutoJapanese"), JapaneseText, Auto, 150.0f, Justify, true, ETextJustifyMethod::Auto },
		};
	}

	static FSlateFontInfo MakeFont()
	{
		return FCoreStyle::GetDefaultFontStyle("Regular", 24);
	}

	/** The style of the rich text blocks; made on the first call, which is outside a transaction */
	static const FTextBlockStyle& GetRichTextStyle()
	{
		static const FTextBlockStyle Style = FTextBlockStyle(FCoreStyle::Get().GetWidgetStyle<FTextBlockStyle>("NormalText")).SetFont(MakeFont());
		return Style;
	}

	/** Prepasses the widget, which lays its text out and measures it */
	static FVector2f MeasureWidget(const TSharedRef<SWidget>& Widget)
	{
		Widget->SlatePrepass(1.0f);
		return FVector2f(Widget->GetDesiredSize());
	}

	static TSharedRef<SWidget> MakeWidget(const FTextCase& Case)
	{
		if (Case.bRichText)
		{
			return SNew(SRichTextBlock)
				.Text(FText::FromString(Case.Text))
				.TextStyle(&GetRichTextStyle())
				.TextShapingMethod(Case.ShapingMethod)
				.WrapTextAt(Case.WrapTextAt)
				.Justification(Case.Justification)
				.JustificationMethod(Case.JustificationMethod);
		}
		return SNew(STextBlock)
			.Text(FText::FromString(Case.Text))
			.Font(MakeFont())
			.TextShapingMethod(Case.ShapingMethod)
			.WrapTextAt(Case.WrapTextAt)
			.Justification(Case.Justification);
	}

	/** Gives the widget a new text, so that its next prepass lays the text out again */
	static void SetWidgetText(const TSharedRef<SWidget>& Widget, const FTextCase& Case, const FString& Text)
	{
		if (Case.bRichText)
		{
			StaticCastSharedRef<SRichTextBlock>(Widget)->SetText(FText::FromString(Text));
		}
		else
		{
			StaticCastSharedRef<STextBlock>(Widget)->SetText(FText::FromString(Text));
		}
	}

	static const TCHAR* const FlushReason = TEXT("Slate.Core.Text.TextLayout.MeasureInTransaction");

	/** Drops every cached face and glyph, so that the next measure loads the faces again */
	static void FlushFontCache()
	{
		FSlateRenderer& Renderer = *FSlateApplication::Get().GetRenderer();
		Renderer.FlushFontCache(FlushReason);
		Renderer.GetFontCache()->ConditionalFlushCache();
	}

	static bool EndedAsAsked(const AutoRTFM::ETransactionResult Result, const bool bAbort)
	{
		return Result == (bAbort ? AutoRTFM::ETransactionResult::AbortedByRequest : AutoRTFM::ETransactionResult::Committed);
	}

	/**
	 * Runs the body inside a transaction, which aborts when asked to, and returns how it ended.
	 * The body is a lambda that has to run closed, so it is instrumented like the body of a transaction.
	 */
	template<typename BodyType>
	static AutoRTFM::ETransactionResult RunInTransaction(AUTORTFM_IMPLICIT_ENABLE const BodyType& Body, const bool bAbort)
	{
		return AutoRTFM::Transact([&Body, bAbort]()
		{
			Body();
			if (bAbort)
			{
				AutoRTFM::AbortTransaction();
			}
		});
	}

	/** Copies a result out of a transaction in the open, so that an abort doesn't roll it back */
	template<typename ValueType>
	static void KeepThroughAbort(ValueType& OutValue, const ValueType& InValue)
	{
		UE_AUTORTFM_OPEN
		{
			OutValue = InValue;
		};
	}

	/** The typeface entry of the default font with this name, or null if the default font has none loaded from a file */
	static const FFontData* FindDefaultFontFile(const FName TypefaceName)
	{
		const FCompositeFont* const DefaultFont = MakeFont().GetCompositeFont();
		if (DefaultFont)
		{
			for (const FTypefaceEntry& Entry : DefaultFont->DefaultTypeface.Fonts)
			{
				if (Entry.Name == TypefaceName && !Entry.Font.GetFontFilename().IsEmpty())
				{
					return &Entry.Font;
				}
			}
		}
		return nullptr;
	}

	/** A composite font of its own around one font file, as a game might make one */
	static FSlateFontInfo MakeStandaloneFont(const FFontData& FontFile)
	{
		const TSharedRef<const FCompositeFont> CompositeFont = MakeShared<FStandaloneCompositeFont>(NAME_None, FontFile.GetFontFilename(), FontFile.GetHinting(), FontFile.GetLoadingPolicy());
		return FSlateFontInfo(CompositeFont, 24);
	}

	/** Reads, from the log of a font-cache flush, how many composite fonts the flush clears */
	class FCompositeFontFlushCounter : public FOutputDevice
	{
	public:
		FCompositeFontFlushCounter()
		{
			GLog->AddOutputDevice(this);
		}

		virtual ~FCompositeFontFlushCounter()
		{
			GLog->RemoveOutputDevice(this);
		}

		virtual void Serialize(const TCHAR* Message, ELogVerbosity::Type Verbosity, const FName& Category) override
		{
			const FStringView Line(Message);
			const int32 Index = Line.Find(TEXT("Clearing "));
			if (Index != INDEX_NONE && Line.Contains(TEXT("entries in composite font map")))
			{
				LastCount = FCString::Atoi(Message + Index + 9);
			}
		}

		/** Flushes the font cache and returns how many composite fonts it cleared, or INDEX_NONE without a log */
		int32 FlushAndCount()
		{
			LastCount = INDEX_NONE;
			// The count is a Display message, which the log configuration may suppress (e.g. LogSlate=Warning)
			const ELogVerbosity::Type Verbosity = LogSlate.GetVerbosity();
			if (Verbosity < ELogVerbosity::Display)
			{
				LogSlate.SetVerbosity(ELogVerbosity::Display);
			}
			FlushFontCache();
			LogSlate.SetVerbosity(Verbosity);
			GLog->Flush();
			return LastCount;
		}

	private:
		std::atomic<int32> LastCount = INDEX_NONE;
	};

	/** Measures with the font measure and with a text block, which go through every cache keyed by the font */
	static FVector2f MeasureWithFont(const FSlateFontInfo& Font)
	{
		const TSharedRef<FSlateFontMeasure> FontMeasure = FSlateApplication::Get().GetRenderer()->GetFontMeasureService();
		const FVector2f Measured = FontMeasure->Measure(LatinText + TEXT(" AVATAR WAVE"), Font);
		const TSharedRef<STextBlock> TextBlock = SNew(STextBlock).Text(FText::FromString(WrappedLatinText)).Font(Font).WrapTextAt(150.0f);
		const FVector2f Prepassed = MeasureWidget(TextBlock);
		return FVector2f(Measured.X + Prepassed.X, Measured.Y + Prepassed.Y);
	}
}

BEGIN_DEFINE_SPEC(FTextLayoutMeasureInTransaction, "Slate.Core.Text.TextLayout.MeasureInTransaction", EAutomationTestFlags::EngineFilter | EAutomationTestFlags_ApplicationContextMask)
	/** Reports and returns false when nothing can run inside a transaction or nothing can be measured */
	bool CanRun();
	/** Measures the case in a transaction after a font-cache flush, and checks the size against a measure outside one */
	void TestTextBlockInTransaction(const UE::SlateCore::Tests::Private::MeasureInTransaction::FTextCase& Case, bool bAbort);
	void TestEqualSize(const FString& What, const FVector2f& Actual, const FVector2f& Expected);
END_DEFINE_SPEC(FTextLayoutMeasureInTransaction)

bool FTextLayoutMeasureInTransaction::CanRun()
{
#if UE_AUTORTFM
	const bool bRuntimeEnabled = AutoRTFM::ForTheRuntime::IsAutoRTFMRuntimeEnabled();
#else
	// Without AutoRTFM compiled in, nothing runs in a transaction
	const bool bRuntimeEnabled = false;
#endif
	if (!bRuntimeEnabled)
	{
		AddInfo(TEXT("Skipped: the AutoRTFM runtime is disabled, so nothing runs inside a transaction."));
		return false;
	}
#if WITH_FREETYPE
	const bool bHasFreeType = true;
#else
	const bool bHasFreeType = false;
#endif
	if (!bHasFreeType)
	{
		AddInfo(TEXT("Skipped: Slate is built without FreeType, so fonts have no size to measure."));
		return false;
	}
	if (!FSlateApplication::IsInitialized() || !FSlateApplication::Get().GetRenderer())
	{
		AddInfo(TEXT("Skipped: Slate isn't initialized, so text can't be measured."));
		return false;
	}
	// The cases flush the font cache and compare the next measure with one from before the flush. Outside the editor, faces can
	// load asynchronously, and a flush neither waits for a pending load nor stops it from completing later, so the spec doesn't
	// change the setting but skips. The editor always loads synchronously (see IsAsyncFontLoadingAllowed).
	const IConsoleVariable* const AsyncLazyLoad = IConsoleManager::Get().FindConsoleVariable(TEXT("Slate.Font.AsyncLazyLoad"));
	if (!GIsEditor && AsyncLazyLoad && AsyncLazyLoad->GetInt() != 0)
	{
		AddInfo(TEXT("Skipped: faces load asynchronously, so a measure right after a flush may not have its face yet."));
		return false;
	}
	// The cases load faces inside the transaction after a flush, which only unloads them in the editor or with this setting
	const IConsoleVariable* const UnloadOnFlush = IConsoleManager::Get().FindConsoleVariable(TEXT("Slate.UnloadFreeTypeDataOnFlush"));
	if (!GIsEditor && UnloadOnFlush && UnloadOnFlush->GetInt() == 0)
	{
		AddInfo(TEXT("Skipped: a font-cache flush keeps the faces loaded, so no face would load inside a transaction."));
		return false;
	}
	return true;
}

void FTextLayoutMeasureInTransaction::TestEqualSize(const FString& What, const FVector2f& Actual, const FVector2f& Expected)
{
	TestEqual(FString::Printf(TEXT("%s: width"), *What), Actual.X, Expected.X, UE_KINDA_SMALL_NUMBER);
	TestEqual(FString::Printf(TEXT("%s: height"), *What), Actual.Y, Expected.Y, UE_KINDA_SMALL_NUMBER);
}

void FTextLayoutMeasureInTransaction::TestTextBlockInTransaction(const UE::SlateCore::Tests::Private::MeasureInTransaction::FTextCase& Case, const bool bAbort)
{
	using namespace UE::SlateCore::Tests::Private::MeasureInTransaction;

	const FVector2f Expected = MeasureWidget(MakeWidget(Case));
	TestTrue(FString::Printf(TEXT("%s has a size outside a transaction"), *Case.Name), Expected.X > 0.0f && Expected.Y > 0.0f);

	FlushFontCache();
	const TSharedRef<SWidget> Widget = MakeWidget(Case);
	const FVector2f SizeBefore = FVector2f(Widget->GetDesiredSize());
	FVector2f Measured = FVector2f::ZeroVector;
	const AutoRTFM::ETransactionResult Result = RunInTransaction([&Widget, &Measured]() { KeepThroughAbort(Measured, MeasureWidget(Widget)); }, bAbort);

	TestTrue(FString::Printf(TEXT("%s: the transaction %s"), *Case.Name, bAbort ? TEXT("aborts") : TEXT("commits")), EndedAsAsked(Result, bAbort));
	TestEqualSize(FString::Printf(TEXT("%s measured in the transaction"), *Case.Name), Measured, Expected);

	if (bAbort)
	{
		// The abort rolls the prepass back, so the widget has its size from before the transaction until it measures again
		TestEqualSize(FString::Printf(TEXT("%s has its size from before the transaction"), *Case.Name), FVector2f(Widget->GetDesiredSize()), SizeBefore);
		TestEqualSize(FString::Printf(TEXT("%s measured again after the abort"), *Case.Name), MeasureWidget(Widget), Expected);
	}
	else
	{
		TestEqualSize(FString::Printf(TEXT("%s keeps the size the transaction committed"), *Case.Name), FVector2f(Widget->GetDesiredSize()), Expected);
	}
	TestEqualSize(FString::Printf(TEXT("%s measured by a new text block afterwards"), *Case.Name), MeasureWidget(MakeWidget(Case)), Expected);
}

void FTextLayoutMeasureInTransaction::Define()
{
	using namespace UE::SlateCore::Tests::Private::MeasureInTransaction;

	Describe("TextBlockPrepass", [this]()
	{
		for (const FTextCase& Case : MakeTextCases())
		{
			for (const bool bAbort : { false, true })
			{
				It(FString::Printf(TEXT("%s.%s"), *Case.Name, bAbort ? TEXT("Aborts") : TEXT("Commits")), [this, Case, bAbort]()
				{
					if (CanRun())
					{
						TestTextBlockInTransaction(Case, bAbort);
					}
				});
			}
		}
	});

	// Text blocks own break iterators and a bidi object from Core, which are made and destroyed with them
	Describe("Lifetime", [this]()
	{
		for (const FTextCase& Case : MakeTextCases())
		{
			for (const bool bAbort : { false, true })
			{
				const FString Ending = bAbort ? TEXT("Aborts") : TEXT("Commits");

				It(FString::Printf(TEXT("ConstructedInTransaction.%s.%s"), *Case.Name, *Ending), [this, Case, bAbort]()
				{
					if (!CanRun())
					{
						return;
					}
					const FVector2f Expected = MeasureWidget(MakeWidget(Case));
					TSharedPtr<SWidget> Kept;
					FVector2f Measured = FVector2f::ZeroVector;
					const AutoRTFM::ETransactionResult Result = RunInTransaction([&Case, &Kept, &Measured]()
					{
						Kept = MakeWidget(Case);
						KeepThroughAbort(Measured, MeasureWidget(Kept.ToSharedRef()));
					}, bAbort);
					TestTrue(TEXT("The transaction ends as asked"), EndedAsAsked(Result, bAbort));
					TestEqualSize(TEXT("Measured in the transaction"), Measured, Expected);
					TestEqual(TEXT("Only a commit hands the widget out"), Kept.IsValid(), !bAbort);
					if (Kept.IsValid())
					{
						TestEqualSize(TEXT("The widget keeps its size"), FVector2f(Kept->GetDesiredSize()), Expected);
						SetWidgetText(Kept.ToSharedRef(), Case, Case.Text + TEXT(" ") + Case.Text);
						TestEqualSize(TEXT("The widget lays out a new text after the commit"), MeasureWidget(Kept.ToSharedRef()),
							MeasureWidget(MakeWidget(FTextCase{ Case.Name, Case.Text + TEXT(" ") + Case.Text, Case.ShapingMethod, Case.WrapTextAt, Case.Justification, Case.bRichText, Case.JustificationMethod })));
					}
				});

				It(FString::Printf(TEXT("ConstructedAndDestroyedInTransaction.%s.%s"), *Case.Name, *Ending), [this, Case, bAbort]()
				{
					if (!CanRun())
					{
						return;
					}
					const FVector2f Expected = MeasureWidget(MakeWidget(Case));
					FVector2f Measured = FVector2f::ZeroVector;
					const AutoRTFM::ETransactionResult Result = RunInTransaction([&Case, &Measured]()
					{
						TSharedPtr<SWidget> Widget = MakeWidget(Case);
						KeepThroughAbort(Measured, MeasureWidget(Widget.ToSharedRef()));
						Widget.Reset();
					}, bAbort);
					TestTrue(TEXT("The transaction ends as asked"), EndedAsAsked(Result, bAbort));
					TestEqualSize(TEXT("Measured in the transaction"), Measured, Expected);
					TestEqualSize(TEXT("A new widget measures the same afterwards"), MeasureWidget(MakeWidget(Case)), Expected);
				});

				It(FString::Printf(TEXT("DestroyedInTransaction.%s.%s"), *Case.Name, *Ending), [this, Case, bAbort]()
				{
					if (!CanRun())
					{
						return;
					}
					TSharedPtr<SWidget> Widget = MakeWidget(Case);
					const FVector2f Expected = MeasureWidget(Widget.ToSharedRef());
					const AutoRTFM::ETransactionResult Result = RunInTransaction([&Widget]()
					{
						Widget.Reset();
					}, bAbort);
					TestTrue(TEXT("The transaction ends as asked"), EndedAsAsked(Result, bAbort));
					TestEqual(TEXT("Only an abort brings the widget back"), Widget.IsValid(), bAbort);
					if (Widget.IsValid())
					{
						// A new text makes the widget lay out again, with the iterators and the bidi object that survived
						const FString NewText = Case.Text + TEXT(" ") + Case.Text;
						SetWidgetText(Widget.ToSharedRef(), Case, NewText);
						TestEqualSize(TEXT("The widget lays out a new text after the abort"), MeasureWidget(Widget.ToSharedRef()),
							MeasureWidget(MakeWidget(FTextCase{ Case.Name, NewText, Case.ShapingMethod, Case.WrapTextAt, Case.Justification, Case.bRichText, Case.JustificationMethod })));
						SetWidgetText(Widget.ToSharedRef(), Case, Case.Text);
						TestEqualSize(TEXT("The widget lays out its text again"), MeasureWidget(Widget.ToSharedRef()), Expected);
					}
				});
			}
		}
	});

	Describe("FontMeasure", [this]()
	{
		// FSlateFontMeasure measures through the character list, not the shaped text of a text layout
		for (const bool bAbort : { false, true })
		{
			It(bAbort ? TEXT("Aborts") : TEXT("Commits"), [this, bAbort]()
			{
				if (!CanRun())
				{
					return;
				}
				const TSharedRef<FSlateFontMeasure> FontMeasure = FSlateApplication::Get().GetRenderer()->GetFontMeasureService();
				const FString Text = LatinText + TEXT(" AVATAR WAVE");
				const FVector2f Expected = FontMeasure->Measure(Text, MakeFont());
				TestTrue(TEXT("The text has a size outside a transaction"), Expected.X > 0.0f && Expected.Y > 0.0f);

				FlushFontCache();
				FontMeasure->FlushCache();
				FVector2f Measured = FVector2f::ZeroVector;
				FVector2f MeasuredText = FVector2f::ZeroVector;
				const AutoRTFM::ETransactionResult Result = RunInTransaction([&FontMeasure, &Text, &Measured, &MeasuredText]()
				{
					KeepThroughAbort(Measured, FontMeasure->Measure(Text, MakeFont()));
					KeepThroughAbort(MeasuredText, FontMeasure->Measure(FText::FromString(Text), MakeFont()));
				}, bAbort);
				TestTrue(TEXT("The transaction ends as asked"), EndedAsAsked(Result, bAbort));
				TestEqualSize(TEXT("Measured in the transaction"), Measured, Expected);
				TestEqualSize(TEXT("Measured as an FText in the transaction"), MeasuredText, Expected);

				// No flush here: after a commit this reads the entries that the transaction cached
				TestEqualSize(TEXT("Measured afterwards"), FontMeasure->Measure(Text, MakeFont()), Expected);
			});
		}

		It("ServiceDestroyedBeforeTheAbort", [this]()
		{
			if (!CanRun())
			{
				return;
			}
			// The abort removes the measure-cache entries that the transaction added, from a service that may be gone by then
			const TSharedRef<FSlateFontCache> FontCache = FSlateApplication::Get().GetRenderer()->GetFontCache();
			const FString Text = LatinText + TEXT(" destroyed service");
			const FVector2f Expected = FSlateApplication::Get().GetRenderer()->GetFontMeasureService()->Measure(Text, MakeFont());
			FVector2f Measured = FVector2f::ZeroVector;
			const AutoRTFM::ETransactionResult Result = RunInTransaction([&FontCache, &Text, &Measured]()
			{
				UE_AUTORTFM_OPEN
				{
					TSharedPtr<FSlateFontMeasure> FontMeasure = FSlateFontMeasure::Create(FontCache);
					Measured = FontMeasure->Measure(Text, MakeFont());
					FontMeasure.Reset();
				};
			}, /*bAbort*/true);
			TestTrue(TEXT("The transaction aborts"), EndedAsAsked(Result, /*bAbort*/true));
			TestEqualSize(TEXT("Measured in the transaction"), Measured, Expected);
			TestEqualSize(TEXT("A new service measures the same afterwards"), FSlateFontMeasure::Create(FontCache)->Measure(Text, MakeFont()), Expected);
		});

		It("ServiceMadeInTheTransaction", [this]()
		{
			if (!CanRun())
			{
				return;
			}
			// The abort frees a service that the transaction made without its destructor, after removing what it cached
			const TSharedRef<FSlateFontCache> FontCache = FSlateApplication::Get().GetRenderer()->GetFontCache();
			const FString Text = LatinText + TEXT(" made in a transaction");
			const FVector2f Expected = FSlateApplication::Get().GetRenderer()->GetFontMeasureService()->Measure(Text, MakeFont());
			FVector2f Measured = FVector2f::ZeroVector;
			const AutoRTFM::ETransactionResult Result = RunInTransaction([&FontCache, &Text, &Measured]()
			{
				const TSharedRef<FSlateFontMeasure> FontMeasure = FSlateFontMeasure::Create(FontCache);
				KeepThroughAbort(Measured, FontMeasure->Measure(Text, MakeFont()));
			}, /*bAbort*/true);
			TestTrue(TEXT("The transaction aborts"), EndedAsAsked(Result, /*bAbort*/true));
			TestEqualSize(TEXT("Measured in the transaction"), Measured, Expected);
			TestEqualSize(TEXT("A new service measures the same afterwards"), FSlateFontMeasure::Create(FontCache)->Measure(Text, MakeFont()), Expected);
		});
	});

	Describe("TransientCompositeFont", [this]()
	{
		// The font caches mustn't keep a composite font that the transaction made after an abort frees it
		for (const bool bAbort : { false, true })
		{
			It(bAbort ? TEXT("Aborts") : TEXT("Commits"), [this, bAbort]()
			{
				if (!CanRun())
				{
					return;
				}
				const FFontData* const RegularFile = FindDefaultFontFile(TEXT("Regular"));
				const FFontData* const BoldFile = FindDefaultFontFile(TEXT("Bold"));
				if (!RegularFile || !BoldFile)
				{
					AddInfo(TEXT("Skipped: the default font has no Regular and Bold typefaces loaded from files."));
					return;
				}
				const FVector2f Expected = MeasureWithFont(MakeStandaloneFont(*RegularFile));
				const FVector2f ExpectedBold = MeasureWithFont(MakeStandaloneFont(*BoldFile));
				TestNotEqual(TEXT("The bold font measures differently"), Expected.X, ExpectedBold.X);

				for (int32 Round = 0; Round < 2; ++Round)
				{
					FSlateFontInfo Kept;
					FVector2f Measured = FVector2f::ZeroVector;
					const AutoRTFM::ETransactionResult Result = RunInTransaction([RegularFile, &Kept, &Measured]()
					{
						const FSlateFontInfo Font = MakeStandaloneFont(*RegularFile);
						KeepThroughAbort(Measured, MeasureWithFont(Font));
						Kept = Font;
					}, bAbort);
					TestTrue(FString::Printf(TEXT("Round %d: the transaction ends as asked"), Round), EndedAsAsked(Result, bAbort));
					TestEqualSize(FString::Printf(TEXT("Round %d: measured in the transaction"), Round), Measured, Expected);
					TestEqual(FString::Printf(TEXT("Round %d: only a commit hands the font out"), Round), Kept.CompositeFont.IsValid(), !bAbort);
					if (!bAbort)
					{
						TestEqualSize(FString::Printf(TEXT("Round %d: the committed font measures the same"), Round), MeasureWithFont(Kept), Expected);
					}

					// New fonts may reuse the memory of the font that the abort freed, and must not find its cache entries
					for (int32 Index = 0; Index < 8; ++Index)
					{
						TestEqualSize(FString::Printf(TEXT("Round %d: a new bold font %d"), Round, Index), MeasureWithFont(MakeStandaloneFont(*BoldFile)), ExpectedBold);
					}

					// The flush releases everything the caches hold, which must not include the freed font
					Kept = FSlateFontInfo();
					FlushFontCache();
					FSlateApplication::Get().GetRenderer()->GetFontMeasureService()->FlushCache();
					TestEqualSize(FString::Printf(TEXT("Round %d: measured after the flush"), Round), MeasureWithFont(MakeStandaloneFont(*RegularFile)), Expected);
				}
			});
		}
	});

	It("TransientCompositeFont.LeavesNoCacheEntryAfterAnAbort", [this]()
	{
		if (!CanRun())
		{
			return;
		}
		const FFontData* const RegularFile = FindDefaultFontFile(TEXT("Regular"));
		if (!RegularFile)
		{
			AddInfo(TEXT("Skipped: the default font has no Regular typeface loaded from a file."));
			return;
		}
		FCompositeFontFlushCounter Counter;
		Counter.FlushAndCount();
		const int32 Baseline = Counter.FlushAndCount();
		if (!TestNotEqual(TEXT("The flush reports how many composite fonts it clears"), Baseline, int32(INDEX_NONE)))
		{
			return;
		}

		FVector2f Measured = FVector2f::ZeroVector;
		const AutoRTFM::ETransactionResult Result = RunInTransaction([RegularFile, &Measured]()
		{
			KeepThroughAbort(Measured, MeasureWithFont(MakeStandaloneFont(*RegularFile)));
		}, /*bAbort*/true);
		TestTrue(TEXT("The transaction aborts"), EndedAsAsked(Result, /*bAbort*/true));
		TestTrue(TEXT("The text has a size in the transaction"), Measured.X > 0.0f && Measured.Y > 0.0f);
		TestEqual(TEXT("The composite font cache has no entry for the font that the abort freed"), Counter.FlushAndCount(), Baseline);
	});

	It("TransientCompositeFont.LeavesNoCacheEntryAfterAnAbortOfManyFonts", [this]()
	{
		if (!CanRun())
		{
			return;
		}
		const FFontData* const RegularFile = FindDefaultFontFile(TEXT("Regular"));
		const FFontData* const BoldFile = FindDefaultFontFile(TEXT("Bold"));
		if (!RegularFile || !BoldFile)
		{
			AddInfo(TEXT("Skipped: the default font has no Regular and Bold typefaces loaded from files."));
			return;
		}
		const FVector2f Expected = MeasureWithFont(MakeStandaloneFont(*RegularFile));
		const FSlateFontInfo KeptOutside = MakeStandaloneFont(*BoldFile);
		const FVector2f ExpectedBold = MeasureWithFont(KeptOutside);
		FCompositeFontFlushCounter Counter;
		Counter.FlushAndCount();
		const int32 Baseline = Counter.FlushAndCount();
		if (!TestNotEqual(TEXT("The flush reports how many composite fonts it clears"), Baseline, int32(INDEX_NONE)))
		{
			return;
		}

		// The abort removes the entries in the reverse order of their adds, while an entry added before it stays
		TestEqualSize(TEXT("The font made before the transaction measures"), MeasureWithFont(KeptOutside), ExpectedBold);
		constexpr int32 FontCount = 32;
		int32 MeasuredCount = 0;
		const AutoRTFM::ETransactionResult Result = RunInTransaction([RegularFile, &Expected, &MeasuredCount]()
		{
			for (int32 Index = 0; Index < FontCount; ++Index)
			{
				const FVector2f Measured = MeasureWithFont(MakeStandaloneFont(*RegularFile));
				if (Measured.Equals(Expected, UE_KINDA_SMALL_NUMBER))
				{
					UE_AUTORTFM_OPEN
					{
						++MeasuredCount;
					};
				}
			}
		}, /*bAbort*/true);
		TestTrue(TEXT("The transaction aborts"), EndedAsAsked(Result, /*bAbort*/true));
		TestEqual(TEXT("Every font measures the same in the transaction"), MeasuredCount, FontCount);
		// Counted before measuring again, which would add the entry back if the abort had removed it
		TestEqual(TEXT("The composite font cache keeps only the font made before the transaction"), Counter.FlushAndCount(), Baseline + 1);
		TestEqualSize(TEXT("The font made before the transaction measures the same afterwards"), MeasureWithFont(KeptOutside), ExpectedBold);
	});

	It("CharacterListWithAKeyThatNeverMatches", [this]()
	{
		if (!CanRun())
		{
			return;
		}
		// A NaN scale makes the key differ from itself, so the cache can't find the entry by its key again. The font is made
		// outside the transaction, so that the references that the entry holds on its composite font show whether it stayed.
		const FFontData* const RegularFile = FindDefaultFontFile(TEXT("Regular"));
		if (!RegularFile)
		{
			AddInfo(TEXT("Skipped: the default font has no Regular typeface loaded from a file."));
			return;
		}
		const FSlateFontInfo Font = MakeStandaloneFont(*RegularFile);
		const int32 ReferencesBefore = Font.CompositeFont.GetSharedReferenceCount();
		const TSharedRef<FSlateFontCache> FontCache = FSlateApplication::Get().GetRenderer()->GetFontCache();
		int32 ReferencesInTransaction = 0;
		const AutoRTFM::ETransactionResult Result = RunInTransaction([&FontCache, &Font, &ReferencesInTransaction]()
		{
			FontCache->GetCharacterList(Font, std::numeric_limits<float>::quiet_NaN());
			KeepThroughAbort(ReferencesInTransaction, Font.CompositeFont.GetSharedReferenceCount());
		}, /*bAbort*/true);
		TestTrue(TEXT("The transaction aborts"), EndedAsAsked(Result, /*bAbort*/true));
		TestTrue(TEXT("The character list holds the composite font in the transaction"), ReferencesInTransaction > ReferencesBefore);
		TestEqual(TEXT("The abort removes the character list"), Font.CompositeFont.GetSharedReferenceCount(), ReferencesBefore);
	});

#if WITH_EDITORONLY_DATA
	It("CharacterListOfAFontChangedInAnAbortedTransaction", [this]()
	{
		if (!CanRun())
		{
			return;
		}
		// A font change marks the composite font dirty, which replaces its character lists on the next lookup. In a
		// transaction the replacement is a new list, which the abort removes, so the lookup after it measures with the
		// font from before the transaction again.
		const FFontData* const RegularFile = FindDefaultFontFile(TEXT("Regular"));
		if (!RegularFile)
		{
			AddInfo(TEXT("Skipped: the default font has no Regular typeface loaded from a file."));
			return;
		}
		const FString& Filename = RegularFile->GetFontFilename();
		const EFontLoadingPolicy LoadingPolicy = RegularFile->GetLoadingPolicy();
		const TSharedRef<FSlateFontMeasure> FontMeasure = FSlateApplication::Get().GetRenderer()->GetFontMeasureService();
		const FString Text = TEXT("the quick brown fox jumps over the lazy dog 0123456789");
		const auto MeasureWithHinting = [&FontMeasure, &Text, &Filename, LoadingPolicy](const EFontHinting Hinting)
		{
			return FontMeasure->Measure(Text, FSlateFontInfo(MakeShared<FStandaloneCompositeFont>(NAME_None, Filename, Hinting, LoadingPolicy), 24));
		};
		const FVector2f Expected = MeasureWithHinting(EFontHinting::None);
		EFontHinting ChangedHinting = EFontHinting::None;
		FVector2f ExpectedChanged = Expected;
		for (const EFontHinting Hinting : { EFontHinting::Monochrome, EFontHinting::Auto, EFontHinting::Default, EFontHinting::AutoLight })
		{
			ExpectedChanged = MeasureWithHinting(Hinting);
			if (!ExpectedChanged.Equals(Expected, UE_KINDA_SMALL_NUMBER))
			{
				ChangedHinting = Hinting;
				break;
			}
		}
		if (ChangedHinting == EFontHinting::None)
		{
			AddInfo(TEXT("Skipped: no hinting mode changes the size of the text with this font."));
			return;
		}

		// The font measures other characters first, so that the transaction adds to a list that exists
		const TSharedRef<FStandaloneCompositeFont> CompositeFont = MakeShared<FStandaloneCompositeFont>(NAME_None, Filename, EFontHinting::None, LoadingPolicy);
		const FSlateFontInfo Font(CompositeFont, 24);
		TestTrue(TEXT("The font has a size before the transaction"), FontMeasure->Measure(TEXT("AVATAR WAVE"), Font).X > 0.0f);
		// Replacing the stale list flushes the font cache, whose invalidation of every widget waits for the transaction to end
		int32 InvalidatedInTransaction = 0;
		int32 InvalidatedAfterwards = 0;
		const FDelegateHandle InvalidateHandle = FSlateApplication::Get().OnInvalidateAllWidgets().AddLambda([&InvalidatedInTransaction, &InvalidatedAfterwards](bool)
		{
			++(AutoRTFM::IsTransactional() ? InvalidatedInTransaction : InvalidatedAfterwards);
		});
		FVector2f Measured = FVector2f::ZeroVector;
		const AutoRTFM::ETransactionResult Result = RunInTransaction([&CompositeFont, &Font, &FontMeasure, &Text, &Measured, &Filename, ChangedHinting, LoadingPolicy]()
		{
			CompositeFont->DefaultTypeface.Fonts[0].Font = FFontData(Filename, ChangedHinting, LoadingPolicy);
			CompositeFont->MakeDirty();
			KeepThroughAbort(Measured, FontMeasure->Measure(Text, Font));
		}, /*bAbort*/true);
		FSlateApplication::Get().OnInvalidateAllWidgets().Remove(InvalidateHandle);
		TestTrue(TEXT("The transaction aborts"), EndedAsAsked(Result, /*bAbort*/true));
		TestEqual(TEXT("No widget is invalidated inside the transaction"), InvalidatedInTransaction, 0);
		TestTrue(TEXT("The widgets are invalidated after the transaction"), InvalidatedAfterwards > 0);
		TestEqualSize(TEXT("The transaction measures with its font change"), Measured, ExpectedChanged);
		TestEqualSize(TEXT("The font measures as before the transaction afterwards"), FontMeasure->Measure(Text, Font), Expected);
	});
#endif // WITH_EDITORONLY_DATA

	Describe("ShapedText", [this]()
	{
		// Shaped text that is made in a transaction belongs to whoever holds it, and an abort mustn't keep it alive
		for (const bool bAbort : { false, true })
		{
			It(bAbort ? TEXT("Aborts") : TEXT("Commits"), [this, bAbort]()
			{
				if (!CanRun())
				{
					return;
				}
				FSlateFontCache& FontCache = *FSlateApplication::Get().GetRenderer()->GetFontCache();
				const int32 Expected = FontCache.ShapeUnidirectionalText(ArabicText, MakeFont(), 1.0f, TextBiDi::ETextDirection::RightToLeft, ETextShapingMethod::FullShaping)->GetMeasuredWidth();

				FlushFontCache();
				TWeakPtr<const FShapedGlyphSequence> WeakShapedText;
				int32 Measured = 0;
				TSharedPtr<const FShapedGlyphSequence> Held;
				const AutoRTFM::ETransactionResult Result = RunInTransaction([&FontCache, &WeakShapedText, &Measured, &Held]()
				{
					const FShapedGlyphSequenceRef ShapedText = FontCache.ShapeUnidirectionalText(ArabicText, MakeFont(), 1.0f, TextBiDi::ETextDirection::RightToLeft, ETextShapingMethod::FullShaping);
					Held = ShapedText;
					const int32 Width = ShapedText->GetMeasuredWidth();
					UE_AUTORTFM_OPEN
					{
						WeakShapedText = ShapedText;
						Measured = Width;
					};
				}, bAbort);
				TestTrue(TEXT("The transaction ends as asked"), EndedAsAsked(Result, bAbort));
				TestEqual(TEXT("The text shaped in the transaction has the same width"), Measured, Expected);
				TestEqual(TEXT("Only a commit hands the shaped text out"), Held.IsValid(), !bAbort);
				Held.Reset();
				TestFalse(TEXT("Nothing else keeps the shaped text alive"), WeakShapedText.IsValid());
			});
		}
	});

	It("SurvivesRepeatedAbortsAndAFlush", [this]()
	{
		if (!CanRun())
		{
			return;
		}
		const TArray<FTextCase> Cases = MakeTextCases();
		TArray<FVector2f> Expected;
		for (const FTextCase& Case : Cases)
		{
			Expected.Add(MeasureWidget(MakeWidget(Case)));
		}
		const TSharedRef<FSlateFontMeasure> FontMeasure = FSlateApplication::Get().GetRenderer()->GetFontMeasureService();
		const FVector2f ExpectedFontMeasure = FontMeasure->Measure(LatinText, MakeFont());

		// Two rounds: the first loads every face in a transaction that aborts, the second finds them cached
		FlushFontCache();
		for (int32 Round = 0; Round < 2; ++Round)
		{
			FontMeasure->FlushCache();
			TArray<FVector2f> Measured;
			Measured.SetNumZeroed(Cases.Num() + 1);
			const AutoRTFM::ETransactionResult Result = RunInTransaction([&Cases, &Measured, &FontMeasure]()
			{
				for (int32 Index = 0; Index < Cases.Num(); ++Index)
				{
					KeepThroughAbort(Measured[Index], MeasureWidget(MakeWidget(Cases[Index])));
				}
				KeepThroughAbort(Measured[Cases.Num()], FontMeasure->Measure(LatinText, MakeFont()));
			}, /*bAbort*/true);
			TestTrue(FString::Printf(TEXT("Round %d aborts"), Round), Result == AutoRTFM::ETransactionResult::AbortedByRequest);
			for (int32 Index = 0; Index < Cases.Num(); ++Index)
			{
				TestEqualSize(FString::Printf(TEXT("Round %d: %s"), Round, *Cases[Index].Name), Measured[Index], Expected[Index]);
			}
			TestEqualSize(FString::Printf(TEXT("Round %d: font measure"), Round), Measured[Cases.Num()], ExpectedFontMeasure);
		}

		// The faces the aborted transactions loaded belong to the font cache, which can still release them
		FlushFontCache();
		FontMeasure->FlushCache();
		for (int32 Index = 0; Index < Cases.Num(); ++Index)
		{
			TestEqualSize(FString::Printf(TEXT("After the flush: %s"), *Cases[Index].Name), MeasureWidget(MakeWidget(Cases[Index])), Expected[Index]);
		}
		TestEqualSize(TEXT("After the flush: font measure"), FontMeasure->Measure(LatinText, MakeFont()), ExpectedFontMeasure);
	});
}

#endif // WITH_DEV_AUTOMATION_TESTS
