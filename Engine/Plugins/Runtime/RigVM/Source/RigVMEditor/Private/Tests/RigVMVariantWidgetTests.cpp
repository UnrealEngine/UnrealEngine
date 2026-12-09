// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#if WITH_DEV_AUTOMATION_TESTS

#include "Misc/AutomationTest.h"
#include "Layout/Children.h"
#include "Layout/Geometry.h"
#include "UObject/SoftObjectPath.h"
#include "Widgets/SRigVMVariantWidget.h"
#include "Widgets/Text/STextBlock.h"

namespace UE::RigVM::VariantWidget::Tests
{
	/** Feeds an SRigVMVariantWidget and counts how often the widget asks for the variant refs. */
	struct FVariantWidgetSource
	{
		FRigVMVariant Variant;
		TArray<FRigVMVariantRef> VariantRefs;
		int32 NumVariantRefsQueries = 0;
	};

	static TSharedRef<SRigVMVariantWidget> MakeVariantWidget(const TSharedRef<FVariantWidgetSource>& Source)
	{
		return SNew(SRigVMVariantWidget)
			.Variant_Lambda([Source]()
			{
				return Source->Variant;
			})
			.VariantRefs_Lambda([Source]()
			{
				++Source->NumVariantRefsQueries;
				return Source->VariantRefs;
			});
	}

	static void TickWidget(const TSharedRef<SRigVMVariantWidget>& Widget, int32 NumTicks)
	{
		for (int32 TickIndex = 0; TickIndex < NumTicks; ++TickIndex)
		{
			Widget->Tick(FGeometry(), static_cast<double>(TickIndex) / 60.0, 1.0f / 60.0f);
		}
	}

	// The list header texts of SRigVMVariantWidget. Automation runs in English.
	static constexpr const TCHAR* NoVariantsText = TEXT("No other variants found.");
	static constexpr const TCHAR* MatchingVariantsText = TEXT("Matching Variants:");

	/**
	 * Returns true if any text block under the widget shows the text.
	 * Tree rows are not realized without a paint, so the tests read the list header text to know whether the list has rows.
	 */
	static bool ShowsText(const TSharedRef<SWidget>& Widget, const FString& Text)
	{
		static const FName TextBlockType(TEXT("STextBlock"));
		if (Widget->GetType() == TextBlockType && StaticCastSharedRef<STextBlock>(Widget)->GetText().ToString() == Text)
		{
			return true;
		}

		FChildren* Children = Widget->GetChildren();
		for (int32 ChildIndex = 0; ChildIndex < Children->Num(); ++ChildIndex)
		{
			if (ShowsText(Children->GetChildAt(ChildIndex), Text))
			{
				return true;
			}
		}
		return false;
	}

	static FRigVMVariantRef MakeOtherVariantRef(const FRigVMVariant& Variant)
	{
		// An asset path, not a subobject path, so the list does not look up a parent asset row.
		return FRigVMVariantRef(FSoftObjectPath(TEXT("/Game/VariantWidgetTests/OtherVariant.OtherVariant")), Variant);
	}
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
	FRigVMVariantWidget_TickDoesNotQueryVariantRefsTest,
	"RigVM.Editor.VariantWidget.TickDoesNotQueryVariantRefs",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FRigVMVariantWidget_TickDoesNotQueryVariantRefsTest::RunTest(const FString& Parameters)
{
	using namespace UE::RigVM::VariantWidget::Tests;

	// Each query of the variant refs scans the asset registry (UE-418653), so the widget must not do it on every frame.
	TSharedRef<FVariantWidgetSource> Source = MakeShared<FVariantWidgetSource>();
	Source->Variant.Guid = FGuid::NewGuid();

	TSharedRef<SRigVMVariantWidget> Widget = MakeVariantWidget(Source);
	TestEqual(TEXT("Construct does not query the variant refs"), Source->NumVariantRefsQueries, 0);

	TickWidget(Widget, 1);
	TestEqual(TEXT("The first tick queries the variant refs once"), Source->NumVariantRefsQueries, 1);

	TickWidget(Widget, 10);
	TestEqual(TEXT("Ticks with an unchanged variant do not query the variant refs"), Source->NumVariantRefsQueries, 1);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
	FRigVMVariantWidget_VariantGuidChangeRefreshesTest,
	"RigVM.Editor.VariantWidget.VariantGuidChangeRefreshesVariantRefs",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FRigVMVariantWidget_VariantGuidChangeRefreshesTest::RunTest(const FString& Parameters)
{
	using namespace UE::RigVM::VariantWidget::Tests;

	// A split, a join, or an undo of one of them gives the subject a new variant guid, so the matching variants change too.
	TSharedRef<FVariantWidgetSource> Source = MakeShared<FVariantWidgetSource>();
	Source->Variant.Guid = FGuid::NewGuid();

	TSharedRef<SRigVMVariantWidget> Widget = MakeVariantWidget(Source);
	TickWidget(Widget, 2);
	const int32 NumQueriesBeforeChange = Source->NumVariantRefsQueries;

	Source->Variant.Guid = FGuid::NewGuid();
	TickWidget(Widget, 5);
	TestEqual(TEXT("A new variant guid queries the variant refs once"), Source->NumVariantRefsQueries, NumQueriesBeforeChange + 1);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
	FRigVMVariantWidget_VariantGuidChangeRebuildsListTest,
	"RigVM.Editor.VariantWidget.VariantGuidChangeRebuildsVariantRefList",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FRigVMVariantWidget_VariantGuidChangeRebuildsListTest::RunTest(const FString& Parameters)
{
	using namespace UE::RigVM::VariantWidget::Tests;

	TSharedRef<FVariantWidgetSource> Source = MakeShared<FVariantWidgetSource>();
	Source->Variant.Guid = FGuid::NewGuid();

	TSharedRef<SRigVMVariantWidget> Widget = MakeVariantWidget(Source);
	TickWidget(Widget, 1);
	TestTrue(TEXT("The list starts empty"), ShowsText(Widget, NoVariantsText));

	// A join gives the subject the guid of another set and adds that set to the list.
	Source->Variant.Guid = FGuid::NewGuid();
	Source->VariantRefs.Add(MakeOtherVariantRef(Source->Variant));
	TickWidget(Widget, 1);
	TestTrue(TEXT("A new variant guid rebuilds the list with the new variant refs"), ShowsText(Widget, MatchingVariantsText));

	// A split gives the subject a new guid that no other function shares.
	Source->Variant.Guid = FGuid::NewGuid();
	Source->VariantRefs.Reset();
	TickWidget(Widget, 1);
	TestTrue(TEXT("A new variant guid rebuilds the list without the old variant refs"), ShowsText(Widget, NoVariantsText));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
	FRigVMVariantWidget_UndoRedoRefreshesTest,
	"RigVM.Editor.VariantWidget.UndoRedoRefreshesVariantRefs",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FRigVMVariantWidget_UndoRedoRefreshesTest::RunTest(const FString& Parameters)
{
	using namespace UE::RigVM::VariantWidget::Tests;

	// An undo of a split on another row changes that row's variant, but not the subject guid.
	TSharedRef<FVariantWidgetSource> Source = MakeShared<FVariantWidgetSource>();
	Source->Variant.Guid = FGuid::NewGuid();

	TSharedRef<SRigVMVariantWidget> Widget = MakeVariantWidget(Source);
	TickWidget(Widget, 1);
	TestTrue(TEXT("The list starts empty"), ShowsText(Widget, NoVariantsText));

	Source->VariantRefs.Add(MakeOtherVariantRef(Source->Variant));
	const int32 NumQueriesBeforeUndo = Source->NumVariantRefsQueries;
	Widget->PostUndo(true);
	TickWidget(Widget, 1);
	TestEqual(TEXT("An undo queries the variant refs once"), Source->NumVariantRefsQueries, NumQueriesBeforeUndo + 1);
	TestTrue(TEXT("An undo rebuilds the list with the new variant refs"), ShowsText(Widget, MatchingVariantsText));

	Source->VariantRefs.Reset();
	Widget->PostRedo(true);
	TickWidget(Widget, 1);
	TestEqual(TEXT("A redo queries the variant refs once"), Source->NumVariantRefsQueries, NumQueriesBeforeUndo + 2);
	TestTrue(TEXT("A redo rebuilds the list with the new variant refs"), ShowsText(Widget, NoVariantsText));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
	FRigVMVariantWidget_UndoRefreshWaitsForTickTest,
	"RigVM.Editor.VariantWidget.UndoRefreshWaitsForTick",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FRigVMVariantWidget_UndoRefreshWaitsForTickTest::RunTest(const FString& Parameters)
{
	using namespace UE::RigVM::VariantWidget::Tests;

	// Every editor undo reaches every live widget, including widgets on hidden tabs, which do not tick.
	TSharedRef<FVariantWidgetSource> Source = MakeShared<FVariantWidgetSource>();
	Source->Variant.Guid = FGuid::NewGuid();

	TSharedRef<SRigVMVariantWidget> Widget = MakeVariantWidget(Source);
	TickWidget(Widget, 1);
	const int32 NumQueriesBeforeUndo = Source->NumVariantRefsQueries;

	Widget->PostUndo(true);
	Widget->PostUndo(true);
	Widget->PostRedo(true);
	TestEqual(TEXT("An undo or redo does not query the variant refs before the next tick"), Source->NumVariantRefsQueries, NumQueriesBeforeUndo);

	TickWidget(Widget, 3);
	TestEqual(TEXT("Several undos and redos before a tick query the variant refs once"), Source->NumVariantRefsQueries, NumQueriesBeforeUndo + 1);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
	FRigVMVariantWidget_UnboundVariantTest,
	"RigVM.Editor.VariantWidget.UnboundVariantDoesNotQueryVariantRefsOnTick",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FRigVMVariantWidget_UnboundVariantTest::RunTest(const FString& Parameters)
{
	using namespace UE::RigVM::VariantWidget::Tests;

	// With no Variant attribute, the guid stays invalid, so the comparison in Tick must not refresh.
	TSharedRef<FVariantWidgetSource> Source = MakeShared<FVariantWidgetSource>();
	TSharedRef<SRigVMVariantWidget> Widget = SNew(SRigVMVariantWidget)
		.VariantRefs_Lambda([Source]()
		{
			++Source->NumVariantRefsQueries;
			return Source->VariantRefs;
		});

	TickWidget(Widget, 5);
	TestEqual(TEXT("Only the first tick queries the variant refs"), Source->NumVariantRefsQueries, 1);
	return true;
}

#endif // WITH_DEV_AUTOMATION_TESTS
