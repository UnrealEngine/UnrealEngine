// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "CoreMinimal.h"
#include "Misc/AutomationTest.h"

#include "FastUpdate/SlateInvalidationWidgetList.h"
#include "Widgets/SBoxPanel.h"
#include "Widgets/SLeafWidget.h"
#include "Widgets/SNullWidget.h"
#include "Widgets/SWindow.h"


#if WITH_AUTOMATION_WORKER & WITH_SLATE_DEBUGGING

#define LOCTEXT_NAMESPACE "Slate.FastPath.InvalidationWidgetList"

//IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSlateInvalidationWidgetListTest, "Slate.InvalidationWidgetList.AddBuildRemove", EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::SmokeFilter)

// EAutomationTestFlags::EnableAutoRTFM is used here because these tests contain
// a number of inner classes that need to be AutoRTFM-enabled as they override
// AutoRTFM-enabled virtual methods, and it's cleaner to just enable AutoRTFM
// for the whole test than to try to annotate all of those inner classes with
// AUTORTFM_ENABLE.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSlateInvalidationWidgetListTest, "Slate.InvalidationWidgetList.AddBuildRemove", EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::EngineFilter | EAutomationTestFlags::EnableAutoRTFM)

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSlateInvalidationWidgetListVolatileUpdateTest, "Slate.InvalidationWidgetList.VolatileUpdate", EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::EngineFilter)

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSlateInvalidationWidgetListRemoveFromTrimmedArrayTest, "Slate.InvalidationWidgetList.RemoveFromTrimmedArray",
	EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::EngineFilter)

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSlateInvalidationWidgetListRemoveAcrossArraysTest, "Slate.InvalidationWidgetList.RemoveAcrossArrays",
	EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::EngineFilter)

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSlateInvalidationWidgetListRemoveWidgetOwnedByAnotherListTest,
	"Slate.InvalidationWidgetList.RemoveWidgetOwnedByAnotherList",
	EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::EngineFilter)

namespace UE::Slate::Private
{

static const bool bUpdateOnlyWhatIsNeeded = false;

class SEmptyLeftWidget : public SLeafWidget
{
public:
	SLATE_BEGIN_ARGS(SEmptyLeftWidget) {}
	SLATE_END_ARGS()

	void Construct(const FArguments& InArgs){}
	virtual FVector2D ComputeDesiredSize(float) const override { return FVector2D{ 100, 100 }; }
	virtual int32 OnPaint(const FPaintArgs& Args, const FGeometry& AllottedGeometry, const FSlateRect& MyCullingRect, FSlateWindowElementList& OutDrawElements, int32 LayerId, const FWidgetStyle& InWidgetStyle, bool bParentEnabled) const override
	{
		return LayerId;
	}
};

TSharedRef<SVerticalBox> AddVerticalBox(TSharedPtr<SVerticalBox> VerticalBox, TCHAR Letter)
{
	FName NewName = *FString::Printf(TEXT("TagVerticalBox-%c"), Letter);
	TSharedRef<SVerticalBox> Result = SNew(SVerticalBox).Tag(NewName);
	if (VerticalBox)
	{
		VerticalBox->AddSlot()[Result];
	}
	return Result;
}

TSharedRef<SWidget> AddEmptyWidget(TSharedPtr<SVerticalBox> VerticalBox, int32 Number)
{
	FName NewName = *FString::Printf(TEXT("TagLeafWidget-%d"), Number);
	TSharedRef<SWidget> Result = SNew(SEmptyLeftWidget).Tag(NewName);
	VerticalBox->AddSlot()[Result];
	return Result;
}

TSharedRef<SVerticalBox> BuildTestUI_ChildOrder(TSharedPtr<SVerticalBox>& WidgetC, TSharedPtr<SVerticalBox>& WidgetE, TSharedPtr<SVerticalBox>& WidgetF)
{
	// A
	//  B (1, 2, 3)
	//  C (4, 5, 6, 7)
	//  Null
	//  D
	//  E (8, 9, 10)
	//  F
	//   G (11, Null, 12)
	//   H (13)
	//   I
	//  J (14)

	TSharedRef<SVerticalBox> Root = AddVerticalBox(nullptr, TEXT('A'));
	{
		TSharedRef<SVerticalBox> Sub = AddVerticalBox(Root, TEXT('B'));
		AddEmptyWidget(Sub, 1);
		AddEmptyWidget(Sub, 2);
		AddEmptyWidget(Sub, 3);
	}
	{
		WidgetC = AddVerticalBox(Root, TEXT('C'));
		AddEmptyWidget(WidgetC, 4);
		AddEmptyWidget(WidgetC, 5);
		AddEmptyWidget(WidgetC, 6);
		AddEmptyWidget(WidgetC, 7);
	}
	Root->AddSlot()[SNullWidget::NullWidget];
	AddVerticalBox(Root, TEXT('D'));
	{
		WidgetE = AddVerticalBox(Root, TEXT('E'));
		AddEmptyWidget(WidgetE, 8);
		AddEmptyWidget(WidgetE, 9);
		AddEmptyWidget(WidgetE, 10);
	}
	{
		WidgetF = AddVerticalBox(Root, TEXT('F'));
		{
			TSharedRef<SVerticalBox> SubSub = AddVerticalBox(WidgetF, TEXT('G'));
			AddEmptyWidget(SubSub, 11);
			SubSub->AddSlot()[SNullWidget::NullWidget];
			AddEmptyWidget(SubSub, 12);
		}
		{
			TSharedRef<SVerticalBox> SubSub = AddVerticalBox(WidgetF, TEXT('H'));
			AddEmptyWidget(SubSub, 13);
		}
		{
			AddVerticalBox(WidgetF, TEXT('I'));
		}
	}
	{
		TSharedRef<SVerticalBox> SubSub = AddVerticalBox(Root, TEXT('J'));
		AddEmptyWidget(SubSub, 14);
	}

	return Root;
}

TSharedRef<SVerticalBox> BuildTestUI_Child(TSharedPtr<SVerticalBox>& WidgetA, TArray<TSharedPtr<SWidget>>& ChildOfWidgetA
	, TSharedPtr<SVerticalBox>& WidgetB, TArray<TSharedPtr<SWidget>>& ChildOfWidgetB
	, TSharedPtr<SVerticalBox>& WidgetC, TArray<TSharedPtr<SWidget>>& ChildOfWidgetC
	, TSharedPtr<SVerticalBox>& WidgetD, TArray<TSharedPtr<SWidget>>& ChildOfWidgetD
	, TSharedPtr<SVerticalBox>& WidgetH, TArray<TSharedPtr<SWidget>>& ChildOfWidgetH)
{
	// A
	//  B (1, 2, 3)
	//  C
	//  D
	//   E (4, 5)
	//   F (6)
	//   G (7)
	//  H (8)
	//  I

	WidgetA = AddVerticalBox(nullptr, TEXT('A'));
	{
		WidgetB = AddVerticalBox(WidgetA, TEXT('B'));
		ChildOfWidgetA.Add(WidgetB);
		ChildOfWidgetB.Add(AddEmptyWidget(WidgetB, 1));
		ChildOfWidgetB.Add(AddEmptyWidget(WidgetB, 2));
		ChildOfWidgetB.Add(AddEmptyWidget(WidgetB, 3));
	}
	{
		WidgetC = AddVerticalBox(WidgetA, TEXT('C'));
		ChildOfWidgetA.Add(WidgetC);
	}
	{
		WidgetD = AddVerticalBox(WidgetA, TEXT('D'));
		ChildOfWidgetA.Add(WidgetD);
		{
			TSharedRef<SVerticalBox> SubSub = AddVerticalBox(WidgetD, TEXT('E'));
			ChildOfWidgetD.Add(SubSub);
			AddEmptyWidget(SubSub, 4);
			AddEmptyWidget(SubSub, 5);
		}
		{
			TSharedRef<SVerticalBox> SubSub = AddVerticalBox(WidgetD, TEXT('F'));
			ChildOfWidgetD.Add(SubSub);
			AddEmptyWidget(SubSub, 6);
		}
		{
			TSharedRef<SVerticalBox> SubSub = AddVerticalBox(WidgetD, TEXT('G'));
			ChildOfWidgetD.Add(SubSub);
			AddEmptyWidget(SubSub, 7);
		}
	}
	{
		WidgetH = AddVerticalBox(WidgetA, TEXT('H'));
		ChildOfWidgetA.Add(WidgetH);
		ChildOfWidgetH.Add(AddEmptyWidget(WidgetH, 8));
	}
	ChildOfWidgetA.Add(AddVerticalBox(WidgetA, TEXT('I')));
	return WidgetA.ToSharedRef();
}

// SEmptyLeftWidget does not override Tick, so SNew disables ticking. Enabling it puts the widgets in the volatile update list.
void EnableTick(const TArray<TSharedRef<SWidget>>& Widgets)
{
	for (const TSharedRef<SWidget>& Widget : Widgets)
	{
		Widget->SetCanTick(true);
	}
}

// Checks the list integrity, and that the volatile update list holds exactly the widgets of the list that need a volatile update, in list order.
void VerifyVolatileList(FAutomationTestBase& Test, FSlateInvalidationWidgetList& List, const TCHAR* Message)
{
	TArray<const SWidget*> WidgetsWithIterator;
	using FWidgetVolatileUpdateIterator = FSlateInvalidationWidgetList::FWidgetVolatileUpdateIterator;
	for (FWidgetVolatileUpdateIterator It = List.CreateWidgetVolatileUpdateIterator(false); It.IsValid(); It.Advance())
	{
		WidgetsWithIterator.Add(List[It.GetCurrentIndex()].GetWidget());
	}

	TArray<const SWidget*> WidgetsWithForEach;
	List.ForEachWidget([&WidgetsWithForEach](const SWidget& Widget)
		{
			if (FSlateInvalidationWidgetList::ShouldBeAddedToVolatileUpdateList(Widget))
			{
				WidgetsWithForEach.Add(&Widget);
			}
		});

	Test.AddErrorIfFalse(List.VerifyWidgetsIndex(), FString::Printf(TEXT("The widget list integrity has failed after '%s'."), Message));
	Test.AddErrorIfFalse(List.VerifySortOrder(), FString::Printf(TEXT("The widget list sort order has failed after '%s'."), Message));
	Test.AddErrorIfFalse(WidgetsWithIterator == WidgetsWithForEach
		, FString::Printf(TEXT("The volatile update list does not match the widgets in the list after '%s'. With iterator: %d. With ForEach: %d.")
			, Message, WidgetsWithIterator.Num(), WidgetsWithForEach.Num()));
}

// Checks that a removed widget has no proxy handle, and that a widget still in the list keeps the handle of its slot.
void VerifyProxyHandle(FAutomationTestBase& Test, FSlateInvalidationWidgetList& List, const SWidget& Widget, bool bExpectedInList
	, const TCHAR* Message)
{
	const FSlateInvalidationWidgetIndex HandleIndex = Widget.GetProxyHandle().GetWidgetIndex();
	const FSlateInvalidationWidgetIndex ExpectedIndex = bExpectedInList ? List.FindWidget(Widget) : FSlateInvalidationWidgetIndex::Invalid;
	Test.AddErrorIfFalse(!bExpectedInList || List.IsValidIndex(ExpectedIndex)
		, FString::Printf(TEXT("%s is missing from the list after '%s'."), *Widget.GetTag().ToString(), Message));
	Test.AddErrorIfFalse(HandleIndex == ExpectedIndex
		, FString::Printf(TEXT("Unexpected proxy handle %s for %s after '%s'."), *HandleIndex.ToString(), *Widget.GetTag().ToString(), Message));
}

// Removes Child from the list, then from its parent.
void RemoveChild(FAutomationTestBase& Test, FSlateInvalidationWidgetList& List, const TSharedRef<SVerticalBox>& Parent
	, const TSharedRef<SWidget>& Child)
{
	const FSlateInvalidationWidgetIndex ChildIndex = List.FindWidget(Child.Get());
	Test.AddErrorIfFalse(List.IsValidIndex(ChildIndex), TEXT("The index of the widget to remove is not valid."));
	List.RemoveWidget(ChildIndex);
	Parent->RemoveSlot(Child);
}

// Checks that List matches a list rebuilt from Root.
void VerifyMatchesRebuiltList(FAutomationTestBase& Test, FSlateInvalidationWidgetList& List, const TSharedRef<SWidget>& Root
	, const FSlateInvalidationWidgetList::FArguments& Args)
{
	FSlateInvalidationWidgetList::FArguments ArgsWithoutAssign = Args;
	ArgsWithoutAssign.bAssignedWidgetIndex = false;
	FSlateInvalidationWidgetList TempList = { FSlateInvalidationRootHandle(), ArgsWithoutAssign };
	TempList.BuildWidgetList(Root);
	Test.AddErrorIfFalse(TempList.DeepCompare(List), TEXT("The list does not match a list rebuilt after the removals."));
}

} // namespace


bool FSlateInvalidationWidgetListTest::RunTest(const FString& Parameters)
{
	FSlateInvalidationWidgetList::FArguments ArgsToTest[] = {{4,2}, {4,3}, {5,1}, {6, 1}};
	for (FSlateInvalidationWidgetList::FArguments Args : ArgsToTest)
	{
		{
			TSharedPtr<SVerticalBox> WidgetA, WidgetB, WidgetC, WidgetD, WidgetH;
			TArray<TSharedPtr<SWidget>> ChildOfWidgetA, ChildOfWidgetB, ChildOfWidgetC, ChildOfWidgetD, ChildOfWidgetH;
			TSharedRef<SVerticalBox> RootChild = UE::Slate::Private::BuildTestUI_Child(WidgetA, ChildOfWidgetA, WidgetB, ChildOfWidgetB, WidgetC, ChildOfWidgetC, WidgetD, ChildOfWidgetD, WidgetH, ChildOfWidgetH);

			FSlateInvalidationWidgetList List = { FSlateInvalidationRootHandle(), Args };
			List.BuildWidgetList(RootChild);
			AddErrorIfFalse(List.VerifyWidgetsIndex(), TEXT("The widget list integrity has failed."));

			{
				TArray<TSharedPtr<SWidget>> FoundChildren = List.FindChildren(WidgetA.ToSharedRef().Get());
				if (ChildOfWidgetA != FoundChildren)
				{
					AddError(TEXT("Was not able to find the child of VerticalBox A."));
				}
			}
			{
				TArray<TSharedPtr<SWidget>> FoundChildren = List.FindChildren(WidgetB.ToSharedRef().Get());
				if (ChildOfWidgetB != FoundChildren)
				{
					AddError(TEXT("Was not able to find the child of VerticalBox B."));
				}
			}
			{
				TArray<TSharedPtr<SWidget>> FoundChildren = List.FindChildren(WidgetC.ToSharedRef().Get());
				if (ChildOfWidgetC != FoundChildren)
				{
					AddError(TEXT("Was not able to find the child of VerticalBox C."));
				}
			}
			{
				TArray<TSharedPtr<SWidget>> FoundChildren = List.FindChildren(WidgetD.ToSharedRef().Get());
				if (ChildOfWidgetD != FoundChildren)
				{
					AddError(TEXT("Was not able to find the child of VerticalBox D."));
				}
			}
			{
				TArray<TSharedPtr<SWidget>> FoundChildren = List.FindChildren(WidgetH.ToSharedRef().Get());
				if (ChildOfWidgetH != FoundChildren)
				{
					AddError(TEXT("Was not able to find the child of VerticalBox H."));
				}
			}
		}

		{
			TSharedPtr<SVerticalBox> WidgetC, WidgetE, WidgetF;
			TSharedRef<SVerticalBox> RootChildOrder = UE::Slate::Private::BuildTestUI_ChildOrder(WidgetC, WidgetE, WidgetF);

			FSlateInvalidationWidgetList List = { FSlateInvalidationRootHandle(), Args };
			List.BuildWidgetList(RootChildOrder);
			AddErrorIfFalse(List.VerifyWidgetsIndex(), TEXT("The widget list integrity has failed."));

			// Remove Second child of F
			{
				List.RemoveWidget(WidgetF->GetAllChildren()->GetChildAt(1).Get());
				WidgetF->RemoveSlot(WidgetF->GetAllChildren()->GetChildAt(1));
				{
					FSlateInvalidationWidgetList::FArguments ArgsWithoutAssign = Args;
					ArgsWithoutAssign.bAssignedWidgetIndex = false;
					FSlateInvalidationWidgetList TempList = { FSlateInvalidationRootHandle(), ArgsWithoutAssign };
					TempList.BuildWidgetList(RootChildOrder);
					if (!TempList.DeepCompare(List))
					{
						AddError(TEXT("Was not able to remove a child of F."));
					}
				}
			}

			// Remove C and F
			{
				{
					const FSlateInvalidationWidgetIndex WidgetIndexF = List.FindWidget(WidgetF.ToSharedRef().Get());
					if (!List.IsValidIndex(WidgetIndexF) || List[WidgetIndexF].GetWidget() != WidgetF.Get())
					{
						AddError(TEXT("The index of F is not valid anymore."));
					}
					List.RemoveWidget(WidgetIndexF);
				}
				{
					const FSlateInvalidationWidgetIndex WidgetIndexC = List.FindWidget(WidgetC.ToSharedRef().Get());
					if (!List.IsValidIndex(WidgetIndexC) || List[WidgetIndexC].GetWidget() != WidgetC.Get())
					{
						AddError(TEXT("The index of C is not valid anymore."));
					}
					List.RemoveWidget(WidgetIndexC);
				}
				RootChildOrder->RemoveSlot(WidgetF.ToSharedRef());
				RootChildOrder->RemoveSlot(WidgetC.ToSharedRef());
				{
					FSlateInvalidationWidgetList::FArguments ArgsWithoutAssign = Args;
					ArgsWithoutAssign.bAssignedWidgetIndex = false;
					FSlateInvalidationWidgetList TempList = { FSlateInvalidationRootHandle(), ArgsWithoutAssign };
					TempList.BuildWidgetList(RootChildOrder);
					if (!TempList.DeepCompare(List))
					{
						AddError(TEXT("Was not able to remove F and C."));
					}
				}
			}
			// remove last item
			{
				int32 ToRemoveIndex = RootChildOrder->GetAllChildren()->Num() - 1;
				TSharedRef<SWidget> RemovedWidget = RootChildOrder->GetAllChildren()->GetChildAt(ToRemoveIndex);
				RootChildOrder->RemoveSlot(RemovedWidget);
				List.RemoveWidget(List.FindWidget(RemovedWidget.Get()));

				{
					FSlateInvalidationWidgetList::FArguments ArgsWithoutAssign = Args;
					ArgsWithoutAssign.bAssignedWidgetIndex = false;
					FSlateInvalidationWidgetList TempList = { FSlateInvalidationRootHandle(), ArgsWithoutAssign };
					TempList.BuildWidgetList(RootChildOrder);
					if (!TempList.DeepCompare(List))
					{
						AddError(TEXT("Was not able to remove the last item of A."));
					}
				}
			}
		}
		{
			TSharedPtr<SVerticalBox> WidgetC, WidgetE, WidgetF;
			TSharedRef<SVerticalBox> RootChildOrder = UE::Slate::Private::BuildTestUI_ChildOrder(WidgetC, WidgetE, WidgetF);

			// Child invalidation
			FSlateInvalidationWidgetList List = { FSlateInvalidationRootHandle(), Args };
			List.BuildWidgetList(RootChildOrder);
			AddErrorIfFalse(List.VerifyWidgetsIndex(), TEXT("The widget list integrity has failed."));

			struct FChildOrderInvalidationCallback_Count : FSlateInvalidationWidgetList::IProcessChildOrderInvalidationCallback
			{
				mutable int32 ChildRemoveCount = 0;
				mutable int32 ReIndexedCount = 0;
				mutable int32 ResortCount = 0;
				mutable int32 BuiltCount = 0;
				virtual void PreChildRemove(const FSlateInvalidationWidgetList::FIndexRange& Range) override { ++ChildRemoveCount; }
				using FReIndexOperation = FSlateInvalidationWidgetList::IProcessChildOrderInvalidationCallback::FReIndexOperation;
				virtual void ProxiesReIndexed(const FReIndexOperation& Operation) override { ++ReIndexedCount; }
				using FReSortOperation = FSlateInvalidationWidgetList::IProcessChildOrderInvalidationCallback::FReSortOperation;
				virtual void ProxiesPreResort(const FReSortOperation& Operation) override { ++ResortCount; }
#if UE_SLATE_WITH_INVALIDATIONWIDGETLIST_CHILDORDERCHECK
				virtual void ProxiesBuilt(const FSlateInvalidationWidgetList::FIndexRange& Range) override { ++BuiltCount; }
#endif
			};

			auto TestRemoveWidget = [&](TSharedPtr<SVerticalBox>& Widget, const TCHAR* Message) -> bool
				{
					FChildOrderInvalidationCallback_Count Callback;
					const bool bIsProxyValid = List.ProcessChildOrderInvalidation(Widget->GetProxyHandle().GetWidgetIndex(), Callback);
					AddErrorIfFalse(bIsProxyValid, FString::Printf(TEXT("The proxy should be valid for '%s'."), Message));
					AddErrorIfFalse(List.VerifyWidgetsIndex(), FString::Printf(TEXT("The widget list integrity has failed for '%s'."), Message));
					AddErrorIfFalse(List.VerifySortOrder(), FString::Printf(TEXT("The widget list sort order has failed for '%s'."), Message));

					{
						FSlateInvalidationWidgetList::FArguments ArgsWithoutAssign = Args;
						ArgsWithoutAssign.bAssignedWidgetIndex = false;
						FSlateInvalidationWidgetList TempList = { FSlateInvalidationRootHandle(), ArgsWithoutAssign };
						TempList.BuildWidgetList(RootChildOrder);
						if (!TempList.DeepCompare(List))
						{
							AddError(FString::Printf(TEXT("Was not able to process invalidation of widget '%s'."), Message));
						}
					}
					return Callback.ChildRemoveCount > 0;
				};

			{
				WidgetF->RemoveSlot(WidgetF->GetAllChildren()->GetChildAt(0));
				bool bChildRemoved = TestRemoveWidget(WidgetF, TEXT("F"));
				AddErrorIfFalse(bChildRemoved, TEXT("F has to removed 1 widget"));
			}

			{
				WidgetE->RemoveSlot(WidgetE->GetAllChildren()->GetChildAt(1));
				bool bChildRemoved = TestRemoveWidget(WidgetE, TEXT("E"));
				AddErrorIfFalse(bChildRemoved, TEXT("E has to removed 1 widget"));
			}

			{
				WidgetC->RemoveSlot(WidgetC->GetAllChildren()->GetChildAt(1));
				WidgetC->RemoveSlot(WidgetC->GetAllChildren()->GetChildAt(1));
				bool bChildRemoved = TestRemoveWidget(WidgetC, TEXT("C"));
				AddErrorIfFalse(bChildRemoved, TEXT("C has to removed 2 widget"));
			}

			{
				bool bChildRemoved = TestRemoveWidget(WidgetC, TEXT("C"));
				bool bUpdateOnlyWhatIsNeeded = UE::Slate::Private::bUpdateOnlyWhatIsNeeded;
				AddErrorIfFalse(!bChildRemoved || !bUpdateOnlyWhatIsNeeded, TEXT("C no widget was removed"));
			}
		}
	}


	{
		// A						//[0]A, B, 1, 2
		//  B (1, 2, 3)				//[1]3, C, 4, 5
		//  C (4, 5, 6, 7)			//[2]6, 7, D, E
		//  Null					//[3]8, 9, 0, F
		//  D						//[4]G, 1, 2, H
		//  E (8, 9, 10)			//[5]3, I, J, 4
		//  F
		//   G (11, Null, 12)
		//   H (13)
		//   I
		//  J (14)

		TSharedPtr<SVerticalBox> WidgetC, WidgetE, WidgetF;
		TSharedRef<SVerticalBox> RootChildOrder = UE::Slate::Private::BuildTestUI_ChildOrder(WidgetC, WidgetE, WidgetF);

		FSlateInvalidationWidgetList::FArguments Arg = { 4,2 };
		FSlateInvalidationWidgetList List = { FSlateInvalidationRootHandle(), Arg };
		List.BuildWidgetList(RootChildOrder);
		AddErrorIfFalse(List.VerifyWidgetsIndex(), TEXT("The widget list integrity has failed."));

		// Test FProcessChildOrderInvalidationResult with G
		{
			struct FChildOrderInvalidationCallback_RemoveG : FSlateInvalidationWidgetList::IProcessChildOrderInvalidationCallback
			{
				virtual ~FChildOrderInvalidationCallback_RemoveG() = default;
				FSlateInvalidationWidgetListTest* Self = nullptr;

				TArray<TTuple<FString, FSlateInvalidationWidgetSortOrder, bool>> PreChildRemoveToCheck;
				virtual void PreChildRemove(const FSlateInvalidationWidgetList::FIndexRange& Range) override
				{
					Self->AddErrorIfFalse(Range.IsValid(), TEXT("The range is not valid."));

					if (PreChildRemoveToCheck.Num() == 0)
					{
						Self->AddError(TEXT("No PreChildRemove was expected"));
					}
					else
					{
						for (const auto& Element : PreChildRemoveToCheck)
						{
							bool bIsIncluded = Range.Include(Element.Get<1>());
							if (bIsIncluded != Element.Get<2>())
							{
								Self->AddError(FString::Printf(TEXT("'%s' should be %s in the PreChildRemove range"), *Element.Get<0>(), (!bIsIncluded ? TEXT("included") : TEXT("not be included"))));
							}
						}
					}
				}

				TArray<TTuple<FString, FSlateInvalidationWidgetSortOrder, bool>> ProxiesReIndexedToCheck;
				using FReIndexOperation = FSlateInvalidationWidgetList::IProcessChildOrderInvalidationCallback::FReIndexOperation;
				virtual void ProxiesReIndexed(const FReIndexOperation& Operation) override
				{
					Self->AddErrorIfFalse(Operation.GetRange().IsValid(), TEXT("The range is not valid."));

					if (ProxiesReIndexedToCheck.Num() == 0)
					{
						Self->AddError(TEXT("No ProxiesReIndexed was expected"));
					}
					else
					{
						for (const auto& Element : ProxiesReIndexedToCheck)
						{
							bool bIsIncluded = Operation.GetRange().Include(Element.Get<1>());
							if (bIsIncluded != Element.Get<2>())
							{
								Self->AddError(FString::Printf(TEXT("'%s' should be %s in the ProxiesReIndexed range"), *Element.Get<0>(), (!bIsIncluded ? TEXT("included") : TEXT("not be included"))));
							}
						}
					}
				}

				TArray<TTuple<FString, FSlateInvalidationWidgetSortOrder, bool>> ProxiesPreResortToCheck;
				using FReSortOperation = FSlateInvalidationWidgetList::IProcessChildOrderInvalidationCallback::FReSortOperation;
				virtual void ProxiesPreResort(const FReSortOperation& Operation) override
				{
					Self->AddErrorIfFalse(Operation.GetRange().IsValid(), TEXT("The range is not valid."));

					if (ProxiesPreResortToCheck.Num() == 0)
					{
						Self->AddError(TEXT("No ProxiesPreResort was expected"));
					}
					else
					{
						for (const auto& Element : ProxiesPreResortToCheck)
						{
							bool bIsIncluded = Operation.GetRange().Include(Element.Get<1>());
							if (bIsIncluded != Element.Get<2>())
							{
								Self->AddError(FString::Printf(TEXT("'%s' should be %s in the ProxiesPreResort range"), *Element.Get<0>(), (!bIsIncluded ? TEXT("included") : TEXT("not be included"))));
							}
						}
					}
				}

#if UE_SLATE_WITH_INVALIDATIONWIDGETLIST_CHILDORDERCHECK
				TArray<TTuple<FString, FSlateInvalidationWidgetSortOrder, bool>> ProxiesBuiltToCheck;
				virtual void ProxiesBuilt(const FSlateInvalidationWidgetList::FIndexRange& Range) override
				{
					Self->AddErrorIfFalse(Range.IsValid(), TEXT("The range is not valid."));

					if (ProxiesBuiltToCheck.Num() == 0)
					{
						Self->AddError(TEXT("No ProxiesBuilt was expected"));
					}
					else
					{
						for (const auto& Element : ProxiesBuiltToCheck)
						{
							bool bIsIncluded = Range.Include(Element.Get<1>());
							if (bIsIncluded != Element.Get<2>())
							{
								Self->AddError(FString::Printf(TEXT("'%s' should be %s in the ProxiesBuilt range"), *Element.Get<0>(), (!bIsIncluded ? TEXT("included") : TEXT("not be included"))));
							}
						}
					}
				}
#endif
			};

			FChildOrderInvalidationCallback_RemoveG CallbackG;
			CallbackG.Self = this;

			const FSlateInvalidationWidgetIndex WidgetIndexC = WidgetC->GetProxyHandle().GetWidgetIndex();
			const FSlateInvalidationWidgetIndex WidgetIndexF = WidgetF->GetProxyHandle().GetWidgetIndex();
			const FSlateInvalidationWidgetIndex WidgetIndexG = WidgetF->GetAllChildren()->GetChildAt(0)->GetProxyHandle().GetWidgetIndex();
			const FSlateInvalidationWidgetIndex WidgetIndex11 = List.IncrementIndex(WidgetIndexG);
			AddErrorIfFalse(WidgetIndex11 == StaticCastSharedRef<SVerticalBox>(WidgetF->GetAllChildren()->GetChildAt(0))->GetAllChildren()->GetChildAt(0)->GetProxyHandle().GetWidgetIndex(), TEXT("Index of 11 is not identical."));
			const FSlateInvalidationWidgetIndex WidgetIndex12 = List.IncrementIndex(WidgetIndex11);
			AddErrorIfFalse(WidgetIndex12 == StaticCastSharedRef<SVerticalBox>(WidgetF->GetAllChildren()->GetChildAt(0))->GetAllChildren()->GetChildAt(2)->GetProxyHandle().GetWidgetIndex(), TEXT("Index of 12 is not identical."));
			const FSlateInvalidationWidgetIndex WidgetIndexH = WidgetF->GetAllChildren()->GetChildAt(1)->GetProxyHandle().GetWidgetIndex();
			const FSlateInvalidationWidgetIndex WidgetIndex13 = List.IncrementIndex(WidgetIndexH);
			AddErrorIfFalse(WidgetIndex13 == StaticCastSharedRef<SVerticalBox>(WidgetF->GetAllChildren()->GetChildAt(1))->GetAllChildren()->GetChildAt(0)->GetProxyHandle().GetWidgetIndex(), TEXT("Index of 13 is not identical."));
			const FSlateInvalidationWidgetIndex WidgetIndexI = List.IncrementIndex(WidgetIndex13);
			const FSlateInvalidationWidgetIndex WidgetIndexJ = List.IncrementIndex(WidgetIndexI);
			const FSlateInvalidationWidgetIndex WidgetIndex14 = List.IncrementIndex(WidgetIndexJ);

			{
				CallbackG.PreChildRemoveToCheck.Emplace(TEXT("C"), FSlateInvalidationWidgetSortOrder{ List, WidgetIndexC }, false);
				CallbackG.PreChildRemoveToCheck.Emplace(TEXT("F"), FSlateInvalidationWidgetSortOrder{ List, WidgetIndexF }, false);
				CallbackG.PreChildRemoveToCheck.Emplace(TEXT("G"), FSlateInvalidationWidgetSortOrder{ List, WidgetIndexG }, true);
				CallbackG.PreChildRemoveToCheck.Emplace(TEXT("11"), FSlateInvalidationWidgetSortOrder{ List, WidgetIndex11 }, true);
				CallbackG.PreChildRemoveToCheck.Emplace(TEXT("12"), FSlateInvalidationWidgetSortOrder{ List, WidgetIndex12 }, true);
				CallbackG.PreChildRemoveToCheck.Emplace(TEXT("H"), FSlateInvalidationWidgetSortOrder{ List, WidgetIndexH }, true);
				CallbackG.PreChildRemoveToCheck.Emplace(TEXT("13"), FSlateInvalidationWidgetSortOrder{ List, WidgetIndex13 }, true);
				CallbackG.PreChildRemoveToCheck.Emplace(TEXT("I"), FSlateInvalidationWidgetSortOrder{ List, WidgetIndexI }, true);
				CallbackG.PreChildRemoveToCheck.Emplace(TEXT("J"), FSlateInvalidationWidgetSortOrder{ List, WidgetIndexJ }, false);
				CallbackG.PreChildRemoveToCheck.Emplace(TEXT("14"), FSlateInvalidationWidgetSortOrder{ List, WidgetIndex14 }, false);
			}

			{
				//No ProxiesReIndexed expected
			}

			{
				//No ProxiesPreResortToCheck expected
			}

			{
#if UE_SLATE_WITH_INVALIDATIONWIDGETLIST_CHILDORDERCHECK
				CallbackG.ProxiesBuiltToCheck.Emplace(TEXT("C"), FSlateInvalidationWidgetSortOrder{ List, WidgetIndexC }, false);
				CallbackG.ProxiesBuiltToCheck.Emplace(TEXT("F"), FSlateInvalidationWidgetSortOrder{ List, WidgetIndexF }, false);
				const FSlateInvalidationWidgetIndex NewWidgetIndexH = WidgetF->GetAllChildren()->GetChildAt(0)->GetProxyHandle().GetWidgetIndex();
				CallbackG.ProxiesBuiltToCheck.Emplace(TEXT("H"), FSlateInvalidationWidgetSortOrder{ List, NewWidgetIndexH }, true);
				const FSlateInvalidationWidgetIndex NewWidgetIndex13 = List.IncrementIndex(NewWidgetIndexH);
				CallbackG.ProxiesBuiltToCheck.Emplace(TEXT("13"), FSlateInvalidationWidgetSortOrder{ List, NewWidgetIndex13 }, true);
				const FSlateInvalidationWidgetIndex NewWidgetIndexI = List.IncrementIndex(NewWidgetIndex13);
				CallbackG.ProxiesBuiltToCheck.Emplace(TEXT("I"), FSlateInvalidationWidgetSortOrder{ List, NewWidgetIndexI }, true);
				const FSlateInvalidationWidgetIndex NewWidgetIndexJ = List.IncrementIndex(NewWidgetIndexI);
				CallbackG.ProxiesBuiltToCheck.Emplace(TEXT("J"), FSlateInvalidationWidgetSortOrder{ List, NewWidgetIndexJ }, false);
				const FSlateInvalidationWidgetIndex NewWidgetIndex14 = List.IncrementIndex(NewWidgetIndexJ);
				CallbackG.ProxiesBuiltToCheck.Emplace(TEXT("14"), FSlateInvalidationWidgetSortOrder{ List, NewWidgetIndex14 }, false);
#endif
			}

			// Remove G
			{
				WidgetF->RemoveSlot(WidgetF->GetAllChildren()->GetChildAt(0));
				bool bIsValid = List.ProcessChildOrderInvalidation(WidgetIndexF, CallbackG);
				AddErrorIfFalse(bIsValid, TEXT("The F widget should still be valid"));
			}
		}
	}

	return true;
}


bool FSlateInvalidationWidgetListVolatileUpdateTest::RunTest(const FString& Parameters)
{
	using namespace UE::Slate::Private;

	using FWidgetAttributeIterator = FSlateInvalidationWidgetList::FWidgetAttributeIterator;
	using FWidgetVolatileUpdateIterator = FSlateInvalidationWidgetList::FWidgetVolatileUpdateIterator;

	// Returns true if WidgetIndex is currently present in the volatile update list.
	auto IsInVolatileList = [](const FSlateInvalidationWidgetList& InList, FSlateInvalidationWidgetIndex InIndex) -> bool
	{
		for (FWidgetVolatileUpdateIterator It = InList.CreateWidgetVolatileUpdateIterator(false); It.IsValid(); It.Advance())
		{
			if (It.GetCurrentIndex() == InIndex)
			{
				return true;
			}
		}
		return false;
	};

	TSharedPtr<SVerticalBox> WidgetC, WidgetE, WidgetF;
	TSharedRef<SVerticalBox> RootChildOrder = BuildTestUI_ChildOrder(WidgetC, WidgetE, WidgetF);

	// SEmptyLeftWidget does not override Tick, so SNew disables ticking. Enabling it again for the following tests.
	TSharedRef<SWidget> LeafWidget = WidgetE->GetAllChildren()->GetChildAt(0);
	LeafWidget->SetCanTick(true);

	FSlateInvalidationWidgetList::FArguments Args = { 4, 2 };
	FSlateInvalidationWidgetList List = { FSlateInvalidationRootHandle(), Args };
	List.BuildWidgetList(RootChildOrder);
	AddErrorIfFalse(List.VerifyWidgetsIndex(), TEXT("The widget list integrity has failed."));

	const FSlateInvalidationWidgetIndex LeafIndex = List.FindWidget(LeafWidget.Get());
	AddErrorIfFalse(List.IsValidIndex(LeafIndex), TEXT("The index of the leaf widget is not valid."));

	// Each iterator raises only its own lock, and releases it when it goes out of scope.
	AddErrorIfFalse(List.Debug_GetNumberOfAttributeLock() == 0 && List.Debug_GetNumberOfVolatileLock() == 0, TEXT("Locks should start at zero."));
	{
		FWidgetAttributeIterator AttributeIterator = List.CreateWidgetAttributeIterator();
		AddErrorIfFalse(List.Debug_GetNumberOfAttributeLock() == 1, TEXT("FWidgetAttributeIterator should raise the attribute lock."));
		AddErrorIfFalse(List.Debug_GetNumberOfVolatileLock() == 0, TEXT("FWidgetAttributeIterator should not raise the volatile lock."));
	}
	AddErrorIfFalse(List.Debug_GetNumberOfAttributeLock() == 0, TEXT("The attribute lock should release on scope exit."));
	{
		FWidgetVolatileUpdateIterator VolatileIterator = List.CreateWidgetVolatileUpdateIterator(false);
		AddErrorIfFalse(List.Debug_GetNumberOfVolatileLock() == 1, TEXT("FWidgetVolatileUpdateIterator should raise the volatile lock."));
		AddErrorIfFalse(List.Debug_GetNumberOfAttributeLock() == 0, TEXT("FWidgetVolatileUpdateIterator should not raise the attribute lock."));
	}
	AddErrorIfFalse(List.Debug_GetNumberOfVolatileLock() == 0, TEXT("The volatile lock should release on scope exit."));

	AddErrorIfFalse(IsInVolatileList(List, LeafIndex), TEXT("The leaf should start in the volatile update list (NeedsTick)."));

	LeafWidget->SetCanTick(false);
	List.ProcessVolatileUpdateInvalidation(List[LeafIndex]);
	AddErrorIfFalse(!IsInVolatileList(List, LeafIndex), TEXT("A widget without volatile flags should be removed from the volatile update list."));

	LeafWidget->SetCanTick(true);
	List.ProcessVolatileUpdateInvalidation(List[LeafIndex]);
	AddErrorIfFalse(IsInVolatileList(List, LeafIndex), TEXT("A widget with NeedsTick should be added to the volatile update list."));

	// ProcessVolatileUpdateInvalidation may run during attribute iteration: the attribute iterator holds
	// NumberOfAttributeLock and walks a different list, so the volatile list can still change. It must not run while a
	// FWidgetVolatileUpdateIterator is active, which it reports by logging an error.
	{
		FWidgetAttributeIterator AttributeIterator = List.CreateWidgetAttributeIterator();
		LeafWidget->SetCanTick(false);
		List.ProcessVolatileUpdateInvalidation(List[LeafIndex]);
		AddErrorIfFalse(!IsInVolatileList(List, LeafIndex), TEXT("The leaf should be removed from the volatile update list after processing under attribute iteration."));
	}
	{
		// The guard logs on every violation. Count 0 means "at least once", which is all this needs to assert.
		AddExpectedError(TEXT("modify the volatile update list while iterating"), EAutomationExpectedErrorFlags::Contains, 0);
		FWidgetVolatileUpdateIterator VolatileIterator = List.CreateWidgetVolatileUpdateIterator(false);
		LeafWidget->SetCanTick(false);
		List.ProcessVolatileUpdateInvalidation(List[LeafIndex]);
	}

	// ProcessAttributeRegistrationInvalidation mutates the registered-attribute list, the same list a
	// FWidgetAttributeIterator walks. Unlike the volatile case, it must not run during attribute iteration,
	// which it reports by logging an error.
	{
		// The leaf has no registered attributes, so the call is a no-op on the list; it still hits the guard.
		AddExpectedError(TEXT("registered attribute list while iterating"), EAutomationExpectedErrorFlags::Contains, 0);
		FWidgetAttributeIterator AttributeIterator = List.CreateWidgetAttributeIterator();
		List.ProcessAttributeRegistrationInvalidation(List[LeafIndex]);
	}
	{
		// The same call during volatile iteration is allowed: the volatile iterator does not lock the
		// registered-attribute list. No error is expected here, so a stray log would fail the test.
		FWidgetVolatileUpdateIterator VolatileIterator = List.CreateWidgetVolatileUpdateIterator(false);
		List.ProcessAttributeRegistrationInvalidation(List[LeafIndex]);
	}

	return true;
}


bool FSlateInvalidationWidgetListRemoveFromTrimmedArrayTest::RunTest(const FString& Parameters)
{
	using namespace UE::Slate::Private;

	// Removing a range that starts at the StartIndex of an array, without cutting the array, only moves the array's StartIndex forward.
	// A later removal from that same array (StartIndex > 0) must keep the volatile-update entries of the widgets that follow the removed range.
	//
	// A						//[0]A, 1, 2, B
	//  1						//[1]b1, b2, b3, 3
	//  2						//[2]4, 5, 6, 7
	//  B (b1, b2, b3)
	//  3, 4, 5, 6, 7

	TArray<TSharedRef<SWidget>> Leaves;
	TSharedRef<SVerticalBox> WidgetA = AddVerticalBox(nullptr, TEXT('A'));
	Leaves.Add(AddEmptyWidget(WidgetA, 1));
	Leaves.Add(AddEmptyWidget(WidgetA, 2));
	TSharedRef<SVerticalBox> WidgetB = AddVerticalBox(WidgetA, TEXT('B'));
	TSharedRef<SWidget> WidgetB1 = AddEmptyWidget(WidgetB, 101);
	TSharedRef<SWidget> WidgetB2 = AddEmptyWidget(WidgetB, 102);
	TSharedRef<SWidget> WidgetB3 = AddEmptyWidget(WidgetB, 103);
	Leaves.Add(WidgetB1);
	Leaves.Add(WidgetB2);
	Leaves.Add(WidgetB3);
	TSharedRef<SWidget> Widget3 = AddEmptyWidget(WidgetA, 3);
	Leaves.Add(Widget3);
	for (int32 Number = 4; Number <= 7; ++Number)
	{
		Leaves.Add(AddEmptyWidget(WidgetA, Number));
	}
	EnableTick(Leaves);

	// NumberElementsLeftBeforeSplitting = 1, so the removals below move the StartIndex instead of cutting the array.
	FSlateInvalidationWidgetList::FArguments Args = { 4, 1 };
	FSlateInvalidationWidgetList List = { FSlateInvalidationRootHandle(), Args };
	List.BuildWidgetList(WidgetA);
	VerifyVolatileList(*this, List, TEXT("Build"));

	// The test relies on b1, b2, b3 and 3 filling the second array: {ArrayIndex, ElementIndex}.
	const FSlateInvalidationWidgetIndex InitialIndex3 = List.FindWidget(Widget3.Get());
	AddErrorIfFalse(List.FindWidget(WidgetB.Get()).ToString() == TEXT("{0, 3}"), TEXT("B is expected at the end of the first array."));
	AddErrorIfFalse(List.FindWidget(WidgetB1.Get()).ToString() == TEXT("{1, 0}"), TEXT("b1 is expected at the start of the second array."));
	AddErrorIfFalse(InitialIndex3.ToString() == TEXT("{1, 3}"), TEXT("3 is expected at the end of the second array."));

	// Remove b1: the array's StartIndex was 0 and becomes 1.
	RemoveChild(*this, List, WidgetB, WidgetB1);
	VerifyVolatileList(*this, List, TEXT("Remove b1"));
	VerifyProxyHandle(*this, List, WidgetB1.Get(), false, TEXT("Remove b1"));

	// Remove b2: the array's StartIndex is 1. Only b2 may be removed from the volatile list, b3 must stay.
	RemoveChild(*this, List, WidgetB, WidgetB2);
	VerifyVolatileList(*this, List, TEXT("Remove b2"));
	VerifyProxyHandle(*this, List, WidgetB2.Get(), false, TEXT("Remove b2"));
	VerifyProxyHandle(*this, List, WidgetB3.Get(), true, TEXT("Remove b2"));

	// Remove B: the range spans two arrays and ends at b3 in the trimmed array (StartIndex 2). Widget 3, after the range in that array, must stay.
	RemoveChild(*this, List, WidgetA, WidgetB);
	VerifyVolatileList(*this, List, TEXT("Remove B"));
	VerifyProxyHandle(*this, List, WidgetB.Get(), false, TEXT("Remove B"));
	VerifyProxyHandle(*this, List, WidgetB3.Get(), false, TEXT("Remove B"));
	VerifyProxyHandle(*this, List, Widget3.Get(), true, TEXT("Remove B"));
	AddErrorIfFalse(List.FindWidget(Widget3.Get()) == InitialIndex3, TEXT("Widget 3 should not have moved."));

	VerifyMatchesRebuiltList(*this, List, WidgetA, Args);

	return true;
}


bool FSlateInvalidationWidgetListRemoveAcrossArraysTest::RunTest(const FString& Parameters)
{
	using namespace UE::Slate::Private;

	// Removing a range that spans more than two arrays deletes the arrays between the first and the last one of the range.
	// Every removed widget loses its proxy handle and its volatile-update entry; the widgets around the range keep theirs.
	//
	// A						//[0]A, 1, C, c1
	//  1						//[1]c2, c3, c4, c5
	//  C (c1 ... c12)			//[2]c6, c7, c8, c9
	//  2						//[3]c10, c11, c12, 2

	TSharedRef<SVerticalBox> WidgetA = AddVerticalBox(nullptr, TEXT('A'));
	TSharedRef<SWidget> Widget1 = AddEmptyWidget(WidgetA, 1);
	TSharedRef<SVerticalBox> WidgetC = AddVerticalBox(WidgetA, TEXT('C'));
	TArray<TSharedRef<SWidget>> ChildrenOfC;
	for (int32 Number = 101; Number <= 112; ++Number)
	{
		ChildrenOfC.Add(AddEmptyWidget(WidgetC, Number));
	}
	TSharedRef<SWidget> Widget2 = AddEmptyWidget(WidgetA, 2);
	EnableTick(ChildrenOfC);
	EnableTick({ Widget1, Widget2 });

	FSlateInvalidationWidgetList::FArguments Args = { 4, 1 };
	FSlateInvalidationWidgetList List = { FSlateInvalidationRootHandle(), Args };
	List.BuildWidgetList(WidgetA);
	VerifyVolatileList(*this, List, TEXT("Build"));

	// The test relies on C's children filling the two middle arrays: {ArrayIndex, ElementIndex}.
	AddErrorIfFalse(List.FindWidget(WidgetC.Get()).ToString() == TEXT("{0, 2}"), TEXT("C is expected in the first array."));
	AddErrorIfFalse(List.FindWidget(ChildrenOfC[1].Get()).ToString() == TEXT("{1, 0}"), TEXT("c2 is expected at the start of the second array."));
	AddErrorIfFalse(List.FindWidget(ChildrenOfC[5].Get()).ToString() == TEXT("{2, 0}"), TEXT("c6 is expected at the start of the third array."));
	AddErrorIfFalse(List.FindWidget(ChildrenOfC[11].Get()).ToString() == TEXT("{3, 2}"), TEXT("c12 is expected in the fourth array."));

	RemoveChild(*this, List, WidgetA, WidgetC);
	VerifyVolatileList(*this, List, TEXT("Remove C"));
	VerifyProxyHandle(*this, List, WidgetC.Get(), false, TEXT("Remove C"));
	for (const TSharedRef<SWidget>& Child : ChildrenOfC)
	{
		VerifyProxyHandle(*this, List, Child.Get(), false, TEXT("Remove C"));
	}
	VerifyProxyHandle(*this, List, WidgetA.Get(), true, TEXT("Remove C"));
	VerifyProxyHandle(*this, List, Widget1.Get(), true, TEXT("Remove C"));
	VerifyProxyHandle(*this, List, Widget2.Get(), true, TEXT("Remove C"));

	VerifyMatchesRebuiltList(*this, List, WidgetA, Args);

	return true;
}


bool FSlateInvalidationWidgetListRemoveWidgetOwnedByAnotherListTest::RunTest(const FString& Parameters)
{
	using namespace UE::Slate::Private;

	// A widget can be added to another invalidation root before it is removed from its previous one.
	// Removing it from the previous list must not clear the proxy handle that now points at the other list.
	// The removed range spans two arrays, so both the reset of the trimmed array and the reset of the first array are covered.
	//
	// P						//[0]P, 1, 2, X
	//  1, 2					//[1]x1, x2, x3, 3
	//  X (x1, x2, x3)			//[2]4, 5
	//  3, 4, 5

	TSharedRef<SVerticalBox> WidgetP = AddVerticalBox(nullptr, TEXT('P'));
	AddEmptyWidget(WidgetP, 1);
	AddEmptyWidget(WidgetP, 2);
	TSharedRef<SVerticalBox> WidgetX = AddVerticalBox(WidgetP, TEXT('X'));
	TArray<TSharedRef<SWidget>> SubtreeOfX = { WidgetX };
	for (int32 Number = 101; Number <= 103; ++Number)
	{
		SubtreeOfX.Add(AddEmptyWidget(WidgetX, Number));
	}
	TSharedRef<SWidget> Widget3 = AddEmptyWidget(WidgetP, 3);
	AddEmptyWidget(WidgetP, 4);
	AddEmptyWidget(WidgetP, 5);

	// No invalidation root is registered with these ids, the lists only need distinct owners.
	const FSlateInvalidationRootHandle OwnerA = FSlateInvalidationRootHandle(MAX_int32);
	const FSlateInvalidationRootHandle OwnerB = FSlateInvalidationRootHandle(MAX_int32 - 1);

	FSlateInvalidationWidgetList::FArguments Args = { 4, 1 };
	FSlateInvalidationWidgetList ListA = { OwnerA, Args };
	ListA.BuildWidgetList(WidgetP);
	AddErrorIfFalse(ListA.FindWidget(WidgetX.Get()).ToString() == TEXT("{0, 3}"), TEXT("X is expected at the end of the first array."));
	AddErrorIfFalse(ListA.FindWidget(Widget3.Get()).ToString() == TEXT("{1, 3}"), TEXT("3 is expected at the end of the second array."));

	// X's subtree moves to the other list, which takes over the proxy handles.
	FSlateInvalidationWidgetList ListB = { OwnerB, Args };
	ListB.BuildWidgetList(WidgetX);
	for (const TSharedRef<SWidget>& Widget : SubtreeOfX)
	{
		AddErrorIfFalse(Widget->GetProxyHandle().GetInvalidationRootHandle() == OwnerB, TEXT("The other list should own the moved widgets."));
	}

	// Then X is removed from the previous list.
	const FSlateInvalidationWidgetIndex IndexOfXInListA = ListA.FindWidget(WidgetX.Get());
	AddErrorIfFalse(ListA.IsValidIndex(IndexOfXInListA), TEXT("X should still be in the previous list."));
	ListA.RemoveWidget(IndexOfXInListA);
	WidgetP->RemoveSlot(WidgetX);
	AddErrorIfFalse(ListA.VerifyWidgetsIndex(), TEXT("The previous list integrity has failed after removing X."));
	VerifyProxyHandle(*this, ListA, Widget3.Get(), true, TEXT("Remove X from the previous list"));

	for (const TSharedRef<SWidget>& Widget : SubtreeOfX)
	{
		const FWidgetProxyHandle ProxyHandle = Widget->GetProxyHandle();
		const FSlateInvalidationWidgetIndex IndexInListB = ListB.FindWidget(Widget.Get());
		AddErrorIfFalse(ListB.IsValidIndex(IndexInListB), FString::Printf(TEXT("%s is missing from the other list."), *Widget->GetTag().ToString()));
		AddErrorIfFalse(ProxyHandle.GetInvalidationRootHandle() == OwnerB && ProxyHandle.GetWidgetIndex() == IndexInListB
			, FString::Printf(TEXT("The proxy handle of %s should still point at the other list."), *Widget->GetTag().ToString()));
	}

	VerifyMatchesRebuiltList(*this, ListA, WidgetP, Args);

	return true;
}

#undef LOCTEXT_NAMESPACE

#endif //WITH_AUTOMATION_WORKER & WITH_SLATE_DEBUGGING
