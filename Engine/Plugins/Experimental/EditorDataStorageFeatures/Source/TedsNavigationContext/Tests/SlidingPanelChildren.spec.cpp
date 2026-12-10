// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Misc/AutomationTest.h"

#if WITH_AUTOMATION_TESTS

#include "Widgets/Layout/SSpacer.h"
#include "Widgets/SlidingPanelChildren.h"

namespace UE::Editor::DataStorage::NavigationContext::Tests
{
	BEGIN_DEFINE_SPEC(FSlidingPanelChildrenSpec,
		"Editor.DataStorage.NavigationContext.SlidingPanelChildren",
		EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

		using FChildren = TSlidingPanelChildren<SWidget, SWidget>;

		TSharedPtr<SWidget> Owner;
		TOptional<FChildren> Panels;

		/** Content widgets by name, so panel order can be read back as a string. */
		TMap<FString, TSharedRef<SWidget>> Contents;

		void AddPanels(const TArray<FString>& Names)
		{
			for (const FString& Name : Names)
			{
				const TSharedRef<SWidget> Content = SNew(SSpacer);
				Contents.Add(Name, Content);
				Panels->AddPanel(SNew(SSpacer), Content);
			}
		}

		FString GetOrder() const
		{
			FString Order;
			for (int32 PanelIndex = 0; PanelIndex < Panels->NumPanels(); ++PanelIndex)
			{
				const TSharedRef<SWidget>& Content = Panels->GetContent(PanelIndex);
				for (const TPair<FString, TSharedRef<SWidget>>& Pair : Contents)
				{
					if (Pair.Value == Content)
					{
						Order += Pair.Key;
					}
				}
			}
			return Order;
		}

		void TestMove(const TCHAR* Start, int32 FromIndex, int32 ToIndex, const TCHAR* Expected)
		{
			TArray<FString> Names;
			for (const TCHAR* Char = Start; *Char; ++Char)
			{
				Names.Add(FString::ConstructFromPtrSize(Char, 1));
			}
			AddPanels(Names);
			Panels->MovePanel(FromIndex, ToIndex);
			TestEqual(FString::Printf(TEXT("MovePanel(%d, %d) on %s"), FromIndex, ToIndex, Start), GetOrder(), FString(Expected));
		}

	END_DEFINE_SPEC(FSlidingPanelChildrenSpec)

	void FSlidingPanelChildrenSpec::Define()
	{
		BeforeEach([this]()
		{
			Owner = SNew(SSpacer);
			Panels.Emplace(Owner.Get());
		});

		AfterEach([this]()
		{
			Panels.Reset();
			Contents.Reset();
			Owner.Reset();
		});

		Describe("MovePanel moves the panel to the given final index", [this]()
		{
			It("moving forward by one", [this]() { TestMove(TEXT("ABC"), 0, 1, TEXT("BAC")); });
			It("moving forward to the end", [this]() { TestMove(TEXT("ABC"), 0, 2, TEXT("BCA")); });
			It("moving forward from the middle", [this]() { TestMove(TEXT("ABCD"), 1, 2, TEXT("ACBD")); });
			It("moving forward by two, not to the end", [this]() { TestMove(TEXT("ABCD"), 0, 2, TEXT("BCAD")); });
			It("moving backward by one", [this]() { TestMove(TEXT("ABC"), 2, 1, TEXT("ACB")); });
			It("moving backward to the start", [this]() { TestMove(TEXT("ABC"), 2, 0, TEXT("CAB")); });
			It("moving to the same index", [this]() { TestMove(TEXT("ABC"), 1, 1, TEXT("ABC")); });

			It("skips leaving panels when moving forward", [this]()
			{
				AddPanels({ TEXT("A"), TEXT("X"), TEXT("B"), TEXT("C") });
				Panels->RemovePanelAt(1);
				Panels->MovePanel(0, 1);
				TestEqual(TEXT("Order"), GetOrder(), FString(TEXT("BAC")));
			});

			It("skips leaving panels when moving backward", [this]()
			{
				AddPanels({ TEXT("A"), TEXT("B"), TEXT("X"), TEXT("C") });
				Panels->RemovePanelAt(2);
				Panels->MovePanel(2, 1);
				TestEqual(TEXT("Order"), GetOrder(), FString(TEXT("ACB")));
			});
		});
	}
} // namespace UE::Editor::DataStorage::NavigationContext::Tests

#endif // WITH_AUTOMATION_TESTS
