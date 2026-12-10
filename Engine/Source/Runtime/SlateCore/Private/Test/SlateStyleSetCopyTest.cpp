// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Misc/AutomationTest.h"

#if WITH_DEV_AUTOMATION_TESTS

#include "Styling/SlateBrush.h"
#include "Styling/SlateStyle.h"

namespace UE::Slate::Test::StyleSetCopy
{
	constexpr EAutomationTestFlags TestFlags = EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::EngineFilter;

	/** A brush owned by a style set that counts its destructions. */
	struct FCountedBrush : public FSlateBrush
	{
		explicit FCountedBrush(int32& InDestroyedCount) : DestroyedCount(InDestroyedCount) {}
		virtual ~FCountedBrush() override { ++DestroyedCount; }
		int32& DestroyedCount;
	};
}

// A copy of FSlateStyleSet shares the owned brushes (BrushResources, DefaultBrush) with the original:
// whichever is destroyed first, each brush is deleted once, by the last style set that owns it.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSlateStyleSetCopyOwnershipTest,
	"Slate.Core.StyleSet.CopyDoesNotDoubleFreeBrushes",
	UE::Slate::Test::StyleSetCopy::TestFlags)
bool FSlateStyleSetCopyOwnershipTest::RunTest(const FString& Parameters)
{
	using namespace UE::Slate::Test::StyleSetCopy;

	// Destroy the original first, then the copy.
	{
		int32 DestroyedCount = 0;
		FSlateStyleSet* Original = new FSlateStyleSet(TEXT("StyleSetCopyTest_Original"));
		FCountedBrush* Brush = new FCountedBrush(DestroyedCount);
		Original->Set(TEXT("Counted"), Brush);

		FSlateStyleSet* Copy = new FSlateStyleSet(*Original);
		TestTrue(TEXT("The copy returns the same brush"), Copy->GetBrush(TEXT("Counted")) == Brush);

		delete Original;
		if (!TestEqual(TEXT("Destroying the original does not delete a brush the copy still owns"), DestroyedCount, 0))
		{
			// The brush is already deleted, so deleting the copy would free it a second time: leak the copy instead of crashing the test run.
			return false;
		}
		TestTrue(TEXT("The copy's brush is still valid after the original is gone"), Copy->GetBrush(TEXT("Counted")) == Brush);
		delete Copy;
		TestEqual(TEXT("The last owner deletes the brush exactly once"), DestroyedCount, 1);
	}

	// Destroy the copy first, then the original.
	{
		int32 DestroyedCount = 0;
		FSlateStyleSet* Original = new FSlateStyleSet(TEXT("StyleSetCopyTest_Original2"));
		Original->Set(TEXT("Counted"), new FCountedBrush(DestroyedCount));

		FSlateStyleSet* Copy = new FSlateStyleSet(*Original);
		delete Copy;
		if (!TestEqual(TEXT("Destroying the copy does not delete a brush the original still owns"), DestroyedCount, 0))
		{
			return false;
		}
		delete Original;
		TestEqual(TEXT("The original deletes the brush exactly once"), DestroyedCount, 1);
	}

	// A style set that was never copied deletes its brushes.
	{
		int32 DestroyedCount = 0;
		FSlateStyleSet* Style = new FSlateStyleSet(TEXT("StyleSetCopyTest_NotCopied"));
		Style->Set(TEXT("Counted"), new FCountedBrush(DestroyedCount));
		delete Style;
		TestEqual(TEXT("An uncopied style set deletes its brush"), DestroyedCount, 1);
	}

	return true;
}

#endif // WITH_DEV_AUTOMATION_TESTS
