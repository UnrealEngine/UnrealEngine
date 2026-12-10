// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Blueprint/UserWidget.h"
#include "Blueprint/WidgetBlueprintGeneratedClass.h"
#include "Blueprint/WidgetTree.h"
#include "Components/Image.h"
#include "Components/Overlay.h"
#include "Containers/UnrealString.h"
#include "CQTest.h"
#include "Editor.h"
#include "Framework/Application/IMenu.h"
#include "Framework/Application/SlateApplication.h"
#include "Internationalization/Text.h"
#include "Kismet2/KismetEditorUtilities.h"
#include "Layout/WidgetPath.h"
#include "Shared/WFTestScope.h"
#include "Templates/SharedPointer.h"
#include "Types/ISlateMetaData.h"
#include "UObject/GarbageCollection.h"
#include "UObject/Package.h"
#include "UObject/UObjectGlobals.h"
#include "UObject/WeakObjectPtr.h"
#include "WFSubsystem.h"
#include "WidgetBlueprint.h"
#include "Widgets/SNullWidget.h"
#include "Widgets/SWFTestPanel.h"
#include "Widgets/SWindow.h"
#include "Widgets/Text/STextBlock.h"

namespace UE::WidgetFinderTests::Identity
{
	/** The first match's string field, or empty when nothing matched. */
	static FString FirstFieldString(const FWidgetFinderQueryResponse& Response, const TCHAR* Field)
	{
		return Response.Results.IsEmpty() ? FString() : FieldString(Response.Results[0], Field);
	}

	/** stableid, parentid and ref, on the test panel's Slate widgets. */
	TEST_CLASS_WITH_FLAGS(WidgetFinderIds, "Editor.WidgetFinder.Identity.Ids", WidgetFinderTestFlags)
	{
		FTestScope Scope;

		BEFORE_EACH() { Scope.Setup(); }
		AFTER_EACH() { Scope.TearDown(); }

		TEST_METHOD(StableId_MatchesExactlyThatWidget)
		{
			if (SkipWithoutPainting(*TestRunner))
			{
				return;
			}

			TestCommandBuilder
				.StartWhen([]() { return IsPanelStored(); })
				.Then([this]()
				{
					const FWidgetFinderQueryResponse Button = RunQueryWithFields(Scoped(TEXT("tag(WFTestButton)")), { FName("stableid") });
					const FString Id = FirstFieldString(Button, TEXT("stableid"));
					ASSERT_THAT(IsFalse(Id.IsEmpty(), TEXT("The button returns its stableid")));

					const FWidgetFinderQueryResponse ById = RunQuery(*FString::Printf(TEXT("stableid(%s)"), *Id));
					ASSERT_THAT(AreEqual(1, ById.TotalMatchCount, TEXT("stableid() matches one widget")));
					ASSERT_THAT(AreEqual(Button.Results[0].Ref.ToString(), ById.Results[0].Ref.ToString(), TEXT("It is the button")));

					ASSERT_THAT(AreEqual(1, RunQuery(*FString::Printf(TEXT("stableid(%s)"), *Id.ToUpper())).TotalMatchCount,
						TEXT("Hex digits match whatever their case")));
				});
		}

		TEST_METHOD(ParentId_ListsTheDirectChildren)
		{
			if (SkipWithoutPainting(*TestRunner))
			{
				return;
			}

			TestCommandBuilder
				.StartWhen([]() { return IsPanelStored(); })
				.Then([this]()
				{
					const FString BoxId = FirstFieldString(RunQueryWithFields(Scoped(TEXT("tag(WFTestBox)")),
						{ FName("stableid") }), TEXT("stableid"));
					ASSERT_THAT(IsFalse(BoxId.IsEmpty(), TEXT("The box returns its stableid")));

					const FWidgetFinderQueryResponse Children = RunQueryWithFields(*FString::Printf(TEXT("parentid(%s)"), *BoxId),
						{ FName("parentid") });
					ASSERT_THAT(IsTrue(Children.TotalMatchCount > 0, TEXT("The box has children")));
					for (const FWidgetFinderQueryMatch& Child : Children.Results)
					{
						ASSERT_THAT(AreEqual(BoxId, FieldString(Child, TEXT("parentid")), TEXT("Each match is a direct child of the box")));
					}
				});
		}

		TEST_METHOD(Ref_FindsTheWidgetItWasReturnedFor)
		{
			if (SkipWithoutPainting(*TestRunner))
			{
				return;
			}

			TestCommandBuilder
				.StartWhen([]() { return IsPanelStored(); })
				.Then([this]()
				{
					const FWidgetFinderQueryResponse Box = RunQueryWithFields(Scoped(TEXT("tag(WFTestBox)")), { FName("stableid") });
					ASSERT_THAT(AreEqual(1, Box.TotalMatchCount, TEXT("One box")));
					const FString Ref = Box.Results[0].Ref.ToString();

					const FWidgetFinderQueryResponse ByRef = RunQueryWithFields(*FString::Printf(TEXT("ref(%s)"), *Ref), { FName("stableid") });
					ASSERT_THAT(AreEqual(1, ByRef.TotalMatchCount, TEXT("ref() matches one widget")));
					ASSERT_THAT(AreEqual(FirstFieldString(Box, TEXT("stableid")), FirstFieldString(ByRef, TEXT("stableid")), TEXT("It is the box")));

					ASSERT_THAT(AreEqual(RunQuery(Scoped(TEXT("under(tag(WFTestBox))"))).TotalMatchCount,
						RunQuery(*FString::Printf(TEXT("under(ref(%s))"), *Ref)).TotalMatchCount,
						TEXT("ref() combines with relationships like any term")));

					ASSERT_THAT(AreEqual(0, RunQuery(TEXT("ref(q_999999999)")).TotalMatchCount, TEXT("An unknown ref matches nothing")));
					ASSERT_THAT(IsTrue(!RunQuery(TEXT("ref(q_*)")).bSuccess,
						TEXT("A glob names no ref, so it is an error rather than an empty result")));
					ASSERT_THAT(IsTrue(!RunQuery(TEXT("ref(*)")).bSuccess, TEXT("And so is the match-any token")));
					ASSERT_THAT(AreEqual(1, RunQuery(*FString::Printf(TEXT("ref(%s)"), *Ref.ToUpper())).TotalMatchCount,
						TEXT("A ref is found whatever its case")));
				});
		}
	};

	inline const TCHAR* UMGWindowTitle = TEXT("WidgetFinderUMGTestWindow");
	inline const TCHAR* UMGOuterWindowTitle = TEXT("WidgetFinderUMGOuterTestWindow");

	/** UMG identity, on a Widget Blueprint the test builds: an overlay holding the image named Icon. */
	TEST_CLASS_WITH_FLAGS(WidgetFinderUMGIdentity, "Editor.WidgetFinder.Identity.UMG", WidgetFinderTestFlags)
	{
		FTestScope Scope;
		TSharedPtr<SWindow> Window;
		FString AssetName;
		TWeakObjectPtr<UImage> IconObject;
		TSharedPtr<SWidget> HeldIconSlate;

		/** A menu opened from the icon, and the text it shows. */
		TSharedPtr<IMenu> IconMenu;
		TSharedPtr<SWidget> IconMenuRow;

		/** Shows a second Widget Blueprint that holds an instance of the first, for the tests that need two owners. */
		TSharedPtr<SWindow> OuterWindow;

		BEFORE_EACH()
		{
			Scope.Setup();

			static int32 NextAssetIndex = 0;
			AssetName = FString::Printf(TEXT("WFTestUMG_%d"), NextAssetIndex++);
			UPackage* Package = CreatePackage(*FString::Printf(TEXT("/Temp/WidgetFinderTests/%s"), *AssetName));
			UWidgetBlueprint* Blueprint = CastChecked<UWidgetBlueprint>(FKismetEditorUtilities::CreateBlueprint(UUserWidget::StaticClass(),
				Package, FName(*AssetName), BPTYPE_Normal, UWidgetBlueprint::StaticClass(), UWidgetBlueprintGeneratedClass::StaticClass()));
			UOverlay* Root = Blueprint->WidgetTree->ConstructWidget<UOverlay>(UOverlay::StaticClass(), TEXT("Root"));
			Blueprint->WidgetTree->RootWidget = Root;
			Root->AddChild(Blueprint->WidgetTree->ConstructWidget<UImage>(UImage::StaticClass(), TEXT("Icon")));
			FKismetEditorUtilities::CompileBlueprint(Blueprint);

			// Owned only through the window's Slate, so dropping the window content lets GC free it.
			UUserWidget* Instance = CreateWidget<UUserWidget>(GEditor->GetEditorWorldContext().World(),
				TSubclassOf<UUserWidget>(Blueprint->GeneratedClass.Get()));
			ASSERT_THAT(IsNotNull(Instance));
			Window = SNew(SWindow)
				.Title(FText::FromString(UMGWindowTitle))
				.ClientSize(FVector2f(200.f, 200.f))
				[
					Instance->TakeWidget()
				];
			FSlateApplication::Get().AddWindow(Window.ToSharedRef());
			TickSlate();
			IconObject = Cast<UImage>(Instance->WidgetTree->FindWidget(TEXT("Icon")));
		}

		AFTER_EACH()
		{
			if (IconMenu.IsValid())
			{
				IconMenu->Dismiss();
				IconMenu.Reset();
			}
			IconMenuRow.Reset();
			HeldIconSlate.Reset();
			if (OuterWindow.IsValid())
			{
				OuterWindow->RequestDestroyWindow();
				OuterWindow.Reset();
			}
			if (Window.IsValid())
			{
				Window->RequestDestroyWindow();
				Window.Reset();
			}
			Scope.TearDown();
		}

		FString InWindow(const TCHAR* Inner) const
		{
			return FString::Printf(TEXT("and(windowtitle(%s), %s)"), UMGWindowTitle, Inner);
		}

		bool IsIconStored() const
		{
			TickSlate();
			return RunQuery(InWindow(TEXT("umgname(Icon)"))).TotalMatchCount == 1;
		}

		TEST_METHOD(Fields_DescribeTheUMGWidget)
		{
			if (SkipWithoutPainting(*TestRunner))
			{
				return;
			}

			TestCommandBuilder
				.StartWhen([this]() { return IsIconStored(); })
				.Then([this]()
				{
					const FWidgetFinderQueryResponse Response = RunQueryWithFields(InWindow(TEXT("umgname(Icon)")),
						{ FName("umgname"), FName("umgclassname"), FName("umgclasspath"),
						  FName("umgassetname"), FName("umgassetpath"), FName("umgsrcobjpath") });
					ASSERT_THAT(AreEqual(1, Response.TotalMatchCount));
					const FWidgetFinderQueryMatch& Icon = Response.Results[0];

					ASSERT_THAT(AreEqual(FString(TEXT("Icon")), FieldString(Icon, TEXT("umgname"))));
					ASSERT_THAT(AreEqual(FString(TEXT("Image")), FieldString(Icon, TEXT("umgclassname"))));
					ASSERT_THAT(AreEqual(FString(TEXT("/Script/UMG.Image")), FieldString(Icon, TEXT("umgclasspath"))));
					ASSERT_THAT(AreEqual(AssetName, FieldString(Icon, TEXT("umgassetname")), TEXT("The Widget Blueprint declaring it")));
					ASSERT_THAT(AreEqual(FString::Printf(TEXT("/Temp/WidgetFinderTests/%s.%s"), *AssetName, *AssetName),
						FieldString(Icon, TEXT("umgassetpath"))));
					ASSERT_THAT(IsTrue(FieldString(Icon, TEXT("umgsrcobjpath")).EndsWith(TEXT(".WidgetTree_0.Icon")),
						*FString::Printf(TEXT("The UImage instance's path, got '%s'"), *FieldString(Icon, TEXT("umgsrcobjpath")))));
				});
		}

		TEST_METHOD(Under_TheUserWidgetClass_FindsItsContent)
		{
			if (SkipWithoutPainting(*TestRunner))
			{
				return;
			}

			TestCommandBuilder
				.StartWhen([this]() { return IsIconStored(); })
				.Then([this]()
				{
					const FString Query = InWindow(*FString::Printf(TEXT("and(under(umgclassname(%s_C)), umgname(Icon))"), *AssetName));
					ASSERT_THAT(AreEqual(1, RunQuery(Query).TotalMatchCount, TEXT("The user widget's own Slate wrapper carries its class")));
				});
		}

		TEST_METHOD(IsA_ListsTheUMGClassHierarchyUpToWidget)
		{
			if (SkipWithoutPainting(*TestRunner))
			{
				return;
			}

			TestCommandBuilder
				.StartWhen([this]() { return IsIconStored(); })
				.Then([this]()
				{
					const FName IsAField(TEXT("umgisa"));
					const FWidgetFinderQueryResponse Icon = RunQueryWithFields(InWindow(TEXT("umgname(Icon)")), { IsAField });
					ASSERT_THAT(AreEqual(1, Icon.TotalMatchCount));
					ASSERT_THAT(AreEqual(FString(TEXT("Image | Widget")), FieldString(Icon.Results[0], TEXT("umgisa")),
						TEXT("The class first, then its parents, ending at Widget")));

					const FWidgetFinderQueryResponse UserWidget = RunQueryWithFields(InWindow(TEXT("umgisa(UserWidget)")), { IsAField });
					ASSERT_THAT(AreEqual(1, UserWidget.TotalMatchCount, TEXT("Only the Widget Blueprint's instance is a user widget")));
					ASSERT_THAT(AreEqual(FString::Printf(TEXT("%s_C | UserWidget | Widget"), *AssetName), FieldString(UserWidget.Results[0],
						TEXT("umgisa"))));

					ASSERT_THAT(AreEqual(1, RunQuery(InWindow(TEXT("and(umgisa(PanelWidget), umgname(Root))"))).TotalMatchCount,
						TEXT("A parent class matches where umgclassname(PanelWidget) would not")));
					ASSERT_THAT(AreEqual(0, RunQuery(InWindow(TEXT("umgclassname(PanelWidget)"))).TotalMatchCount));
					ASSERT_THAT(AreEqual(0, RunQuery(InWindow(TEXT("and(umgisa(PanelWidget), umgname(Icon))"))).TotalMatchCount,
						TEXT("An image is not a panel")));
					ASSERT_THAT(AreEqual(0, RunQuery(InWindow(TEXT("umgisa(Object)"))).TotalMatchCount, TEXT("The hierarchy ends at Widget")));
				});
		}

		TEST_METHOD(IsIn_ListsTheOwningUserWidgetsOutermostFirst)
		{
			if (SkipWithoutPainting(*TestRunner))
			{
				return;
			}

			// A second Widget Blueprint holding an instance of the first, named Inner, so that instance's Icon has two owners.
			UClass* InnerClass = FindObject<UClass>(nullptr, *FString::Printf(TEXT("/Temp/WidgetFinderTests/%s.%s_C"), *AssetName, *AssetName));
			ASSERT_THAT(IsNotNull(InnerClass));
			const FString OuterName = AssetName + TEXT("_Outer");
			UPackage* Package = CreatePackage(*FString::Printf(TEXT("/Temp/WidgetFinderTests/%s"), *OuterName));
			UWidgetBlueprint* Blueprint = CastChecked<UWidgetBlueprint>(FKismetEditorUtilities::CreateBlueprint(UUserWidget::StaticClass(),
				Package, FName(*OuterName), BPTYPE_Normal, UWidgetBlueprint::StaticClass(), UWidgetBlueprintGeneratedClass::StaticClass()));
			UOverlay* Root = Blueprint->WidgetTree->ConstructWidget<UOverlay>(UOverlay::StaticClass(), TEXT("Root"));
			Blueprint->WidgetTree->RootWidget = Root;
			Root->AddChild(Blueprint->WidgetTree->ConstructWidget<UUserWidget>(TSubclassOf<UUserWidget>(InnerClass), TEXT("Inner")));
			FKismetEditorUtilities::CompileBlueprint(Blueprint);

			UUserWidget* Instance = CreateWidget<UUserWidget>(GEditor->GetEditorWorldContext().World(),
				TSubclassOf<UUserWidget>(Blueprint->GeneratedClass.Get()));
			ASSERT_THAT(IsNotNull(Instance));
			OuterWindow = SNew(SWindow)
				.Title(FText::FromString(UMGOuterWindowTitle))
				.ClientSize(FVector2f(200.f, 200.f))
				[
					Instance->TakeWidget()
				];
			FSlateApplication::Get().AddWindow(OuterWindow.ToSharedRef());

			const auto InOuterWindow = [](const FString& Inner)
			{
				return FString::Printf(TEXT("and(windowtitle(%s), %s)"), UMGOuterWindowTitle, *Inner);
			};
			const FName ChainField(TEXT("umgisin"));

			TestCommandBuilder
				.StartWhen([this, InOuterWindow]()
				{
					TickSlate();
					return IsIconStored() && RunQuery(InOuterWindow(TEXT("umgname(Icon)"))).TotalMatchCount == 1;
				})
				.Then([this, InOuterWindow, OuterName, ChainField]()
				{
					const FWidgetFinderQueryResponse Nested = RunQueryWithFields(InOuterWindow(TEXT("umgname(Icon)")), { ChainField });
					ASSERT_THAT(AreEqual(1, Nested.TotalMatchCount));
					ASSERT_THAT(AreEqual(FString::Printf(TEXT("%s_C | %s_C"), *OuterName, *AssetName),
						FieldString(Nested.Results[0], TEXT("umgisin")),
						TEXT("Both owners, outermost first")));

					const FWidgetFinderQueryResponse Single = RunQueryWithFields(InWindow(TEXT("umgname(Icon)")), { ChainField });
					ASSERT_THAT(AreEqual(1, Single.TotalMatchCount));
					ASSERT_THAT(AreEqual(AssetName + TEXT("_C"), FieldString(Single.Results[0], TEXT("umgisin")),
						TEXT("The same Blueprint shown alone has one owner")));

					ASSERT_THAT(AreEqual(1,
						RunQuery(InOuterWindow(FString::Printf(TEXT("and(umgname(Icon), umgisin(%s_C))"), *OuterName))).TotalMatchCount,
						TEXT("A class matches at any level of the chain")));
					ASSERT_THAT(AreEqual(1,
						RunQuery(InOuterWindow(FString::Printf(TEXT("and(umgname(Icon), umgisin(%s_C))"), *AssetName))).TotalMatchCount,
						TEXT("The innermost owner matches too")));
					ASSERT_THAT(AreEqual(0,
						RunQuery(InOuterWindow(FString::Printf(TEXT("and(umgname(Icon), umgisin(%s))"), *AssetName))).TotalMatchCount,
						TEXT("Each class matches whole, not as a part of the joined list")));
					ASSERT_THAT(AreEqual(0,
						RunQuery(InOuterWindow(FString::Printf(TEXT("and(umgclassname(%s_C), umgisin(*))"), *OuterName))).TotalMatchCount,
						TEXT("The outermost user widget has no owner")));
					ASSERT_THAT(AreEqual(0, RunQuery(InWindow(*FString::Printf(TEXT("umgisin(%s_C)"), *OuterName))).TotalMatchCount,
						TEXT("The Blueprint shown alone is not owned by the outer one")));
				});
		}

		TEST_METHOD(Any_SkipsTheUMGPathsAndClassLists)
		{
			if (SkipWithoutPainting(*TestRunner))
			{
				return;
			}

			TestCommandBuilder
				.StartWhen([this]() { return IsIconStored(); })
				.Then([this]()
				{
					const auto CountOf = [this](const FString& Inner)
					{
						const FWidgetFinderQueryResponse Response = RunQuery(InWindow(*Inner));
						return Response.bSuccess ? Response.TotalMatchCount : INDEX_NONE;
					};

					const int32 ByName = CountOf(TEXT("any(Icon)"));
					ASSERT_THAT(AreEqual(1, ByName, *FString::Printf(TEXT("any reads umgname, got %d"), ByName)));
					ASSERT_THAT(AreEqual(1, CountOf(FString::Printf(TEXT("any(*%s*)"), *AssetName)),
						TEXT("And umgclassname, so the Widget Blueprint's name finds the user widget alone, not every widget it declares")));
					ASSERT_THAT(IsTrue(CountOf(FString::Printf(TEXT("umgassetname(%s)"), *AssetName)) >= 2,
						TEXT("Which the umgassetname term does find")));

					// Every UMG widget's object path holds WidgetTree, so the term finds them and any must not.
					ASSERT_THAT(IsTrue(CountOf(TEXT("umgsrcobjpath(*WidgetTree*)")) >= 2, TEXT("The path term matches the tree's widgets")));
					ASSERT_THAT(AreEqual(0, CountOf(TEXT("any(*WidgetTree*)")), TEXT("any does not read the object path")));
					ASSERT_THAT(IsTrue(CountOf(TEXT("umgisa(UserWidget)")) >= 1, TEXT("The class list term matches the user widget")));
					ASSERT_THAT(AreEqual(0, CountOf(TEXT("any(UserWidget)")), TEXT("any does not read the class list")));
				});
		}

		TEST_METHOD(SlateWidgets_HaveNoUMGIdentity)
		{
			if (SkipWithoutPainting(*TestRunner))
			{
				return;
			}

			TestCommandBuilder
				.StartWhen([]() { return IsPanelStored(); })
				.Then([this]()
				{
					ASSERT_THAT(AreEqual(0, RunQuery(Scoped(TEXT("umgclassname(*)"))).TotalMatchCount,
						TEXT("The Slate test panel has no UMG identity")));
				});
		}

		/**
		 * A Slate widget kept alive past its UWidget, as a Blueprint compile leaves a displayed one. Its brush
		 * points into the freed UImage, so the store must drop it without extracting it.
		 */
		TEST_METHOD(OwnerGone_DropsTheRowWithoutReadingTheWidget)
		{
			if (SkipWithoutPainting(*TestRunner))
			{
				return;
			}

			TestCommandBuilder
				.StartWhen([this]() { return IsIconStored(); })
				.Then([this]()
				{
					ASSERT_THAT(IsTrue(IconObject.IsValid()));
					HeldIconSlate = IconObject->GetCachedWidget();
					ASSERT_THAT(IsTrue(HeldIconSlate.IsValid()));

					Window->SetContent(SNullWidget::NullWidget);
					TickSlate();
					CollectGarbage(GARBAGE_COLLECTION_KEEPFLAGS, /*bPerformFullPurge*/ true);
					ASSERT_THAT(IsFalse(IconObject.IsValid(/*bEvenIfGarbage*/ true), TEXT("GC freed the UImage the SImage points into")));

					// A real invalidation, so the store re-processes the widget as it would after a compile.
					HeldIconSlate->Invalidate(EInvalidateWidgetReason::Paint);
				})
				.Until([this]()
				{
					TickSlate();
					return RunQuery(*FString::Printf(TEXT("and(umgassetname(%s), type(SImage))"), *AssetName)).TotalMatchCount == 0;
				}, FTimespan::FromSeconds(10.0))
				.Then([this]()
				{
					ASSERT_THAT(IsTrue(HeldIconSlate.IsValid(), TEXT("The SImage is still alive, so only the guard can have dropped its row")));
				});
		}

		/**
		 * A menu's content sits under its own window, with no UMG ancestor, yet it can read the UWidget the menu
		 * was opened from (a combo box's rows read its item style), so it goes when that UWidget does.
		 */
		TEST_METHOD(OwnerGone_DropsTheMenuOpenedFromIt)
		{
			if (SkipWithoutPainting(*TestRunner))
			{
				return;
			}

			TestCommandBuilder
				.StartWhen([this]() { return IsIconStored(); })
				.Then([this]()
				{
					ASSERT_THAT(IsTrue(IconObject.IsValid()));
					HeldIconSlate = IconObject->GetCachedWidget();
					ASSERT_THAT(IsTrue(HeldIconSlate.IsValid()));

					const TSharedRef<STextBlock> Row = SNew(STextBlock).Text(FText::FromString(TEXT("WFTestMenuRow")));
					Row->AddMetadata(MakeShared<FTagMetaData>(FName("WFTestMenuRow")));
					IconMenuRow = Row;
					IconMenu = FSlateApplication::Get().PushMenu(HeldIconSlate.ToSharedRef(), FWidgetPath(), Row,
						Window->GetPositionInScreen(), FPopupTransitionEffect(FPopupTransitionEffect::None), /*bFocusImmediately*/ false);
					ASSERT_THAT(IsTrue(IconMenu.IsValid()));
				})
				.Until([]()
				{
					TickSlate();
					return RunQuery(TEXT("tag(WFTestMenuRow)")).TotalMatchCount == 1;
				}, FTimespan::FromSeconds(10.0))
				.Then([this]()
				{
					Window->SetContent(SNullWidget::NullWidget);
					TickSlate();
					CollectGarbage(GARBAGE_COLLECTION_KEEPFLAGS, /*bPerformFullPurge*/ true);
					ASSERT_THAT(IsFalse(IconObject.IsValid(/*bEvenIfGarbage*/ true), TEXT("GC freed the UImage the menu was opened from")));

					IconMenuRow->Invalidate(EInvalidateWidgetReason::Paint);
				})
				.Until([]()
				{
					TickSlate();
					// A query that fails also reports no match, and would end the wait without the row having been dropped.
					const FWidgetFinderQueryResponse Response = RunQuery(TEXT("tag(WFTestMenuRow)"));
					return Response.bSuccess && Response.TotalMatchCount == 0;
				}, FTimespan::FromSeconds(10.0))
				.Then([this]()
				{
					ASSERT_THAT(IsTrue(IconMenuRow.IsValid() && HeldIconSlate.IsValid(),
						TEXT("The menu's text and the SImage are still alive, so only the guard can have dropped the row")));
				});
		}
	};
}
