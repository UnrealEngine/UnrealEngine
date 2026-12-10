// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#if WITH_DEV_AUTOMATION_TESTS

#include "WidgetAnalysis/WidgetConnectionMapper.h"
#include "WidgetAnalysisTestFixtures.h"
#include "UMGEditorTestFlags.h"
#include "WidgetAnalysisTestUtils.h"
#include "WidgetBlueprintEditorSubsystem.h"

#include "Blueprint/WidgetTree.h"
#include "Components/Button.h"
#include "Components/TextBlock.h"
#include "Components/VerticalBox.h"
#include "Editor.h"
#include "EdGraph/EdGraph.h"
#include "EdGraphSchema_K2.h"
#include "Engine/Blueprint.h"
#include "Engine/BlueprintGeneratedClass.h"
#include "K2Node_AddDelegate.h"
#include "K2Node_ComponentBoundEvent.h"
#include "K2Node_VariableGet.h"
#include "Kismet2/BlueprintEditorUtils.h"
#include "Kismet2/KismetEditorUtilities.h"
#include "Kismet/KismetTextLibrary.h"
#include "HAL/PlatformTime.h"
#include "Misc/AutomationTest.h"
#include "Misc/PackageName.h"
#include "UObject/Package.h"
#include "WidgetBlueprint.h"

BEGIN_DEFINE_SPEC(
	FWidgetConnectionMapperTest,
	"Editor.UMG.WidgetBlueprint.Analysis.ConnectionMap",
	UE::UMGEditor::Tests::Flags)

UWidgetBlueprint* TestBP = nullptr;
int32 TestCounter = 0;

/** Builds a fresh TestBP with one Connected LegacyPropertyBinding row and one child Button
 *  contributing several Unconnected Delegate rows. Shared setup for tests that just need at least
 *  one Connected and one Unconnected row present. */
void BuildMixedConnectionsWidget();

END_DEFINE_SPEC(FWidgetConnectionMapperTest)

void FWidgetConnectionMapperTest::BuildMixedConnectionsWidget()
{
	TestBP = UE::UMGEditor::Tests::MakeEmptyWidgetBlueprintForTest(TEXT("WBP_ConnMapperTest_"), TestCounter);

	UVerticalBox* Stack = TestBP->WidgetTree->ConstructWidget<UVerticalBox>(UVerticalBox::StaticClass(), TEXT("Root"));
	TestBP->WidgetTree->RootWidget = Stack;

	UTextBlock* Text = TestBP->WidgetTree->ConstructWidget<UTextBlock>(UTextBlock::StaticClass(), TEXT("Solo"));
	Stack->AddChildToVerticalBox(Text);

	UButton* Button = TestBP->WidgetTree->ConstructWidget<UButton>(UButton::StaticClass(), TEXT("Btn"));
	Stack->AddChildToVerticalBox(Button);

	FDelegateEditorBinding LegacyBinding;
	LegacyBinding.ObjectName = TEXT("Solo");
	LegacyBinding.PropertyName = TEXT("Text");
	LegacyBinding.FunctionName = TEXT("GetSoloText");
	LegacyBinding.Kind = EBindingKind::Function;
	TestBP->Bindings.Add(LegacyBinding);
}

void FWidgetConnectionMapperTest::Define()
{
	BeforeEach([this]()
	{
		UE::UMGEditor::Tests::RegisterTestMountPoint();
	});
	AfterEach([this]()
	{
		TestBP = nullptr;
		UE::UMGEditor::Tests::UnregisterTestMountPoint();
	});


	Describe("GetWidgetConnectionMap EventBinding rows", [this]()
	{

		It("a classic Bind-Event-to-X node reports Connected with KindDetail=blueprint_bind", [this]()
		{
			TestBP = UE::UMGEditor::Tests::MakeEmptyWidgetBlueprintForTest(TEXT("WBP_ConnMapperTest_"), TestCounter);
			UButton* Button = TestBP->WidgetTree->ConstructWidget<UButton>(UButton::StaticClass(), TEXT("Btn"));
			TestBP->WidgetTree->RootWidget = Button;
			Button->bIsVariable = true;
			FKismetEditorUtilities::CompileBlueprint(TestBP);

			UEdGraph* EventGraph = TestBP->UbergraphPages.Num() > 0 ? ToRawPtr(TestBP->UbergraphPages[0]) : nullptr;
			TestNotNull(TEXT("EventGraph"), EventGraph);
			if (!EventGraph)
			{
				return;
			}

			FObjectProperty* ButtonProperty = CastField<FObjectProperty>(TestBP->GeneratedClass->FindPropertyByName(TEXT("Btn")));
			FMulticastDelegateProperty* OnClickedProperty = CastField<FMulticastDelegateProperty>(UButton::StaticClass()->FindPropertyByName(TEXT("OnClicked")));
			TestNotNull(TEXT("Btn variable property"), ButtonProperty);
			TestNotNull(TEXT("UButton::OnClicked exists"), OnClickedProperty);
			if (!ButtonProperty || !OnClickedProperty)
			{
				return;
			}

			UK2Node_ComponentBoundEvent* BoundEvent = NewObject<UK2Node_ComponentBoundEvent>(EventGraph);
			BoundEvent->InitializeComponentBoundEventParams(ButtonProperty, OnClickedProperty);
			BoundEvent->CreateNewGuid();
			EventGraph->AddNode(BoundEvent, /*bUserAction=*/false, /*bSelectNewNode=*/false);
			BoundEvent->AllocateDefaultPins();

			const FWidgetConnectionMapResult Result = UWidgetBlueprintEditorSubsystem::Get()->GetWidgetConnectionMap(TestBP);

			const FWidgetConnectionEntry* Row = Result.Connections.FindByPredicate([](const FWidgetConnectionEntry& Entry)
			{
				return Entry.Kind == EWidgetConnectionKind::EventBinding && Entry.KindDetail == TEXT("blueprint_bind");
			});
			TestNotNull(TEXT("blueprint_bind event-binding row found"), Row);
			if (!Row)
			{
				return;
			}
			TestTrue(TEXT("status is Connected"), Row->Status == EWidgetConnectionStatus::Connected);
			TestEqual(TEXT("widget"), Row->Widget, FString(TEXT("Btn")));
		});
	});

	Describe("GetWidgetConnectionMap Delegate rows", [this]()
	{
		It("a wired AddDelegate registration reports Connected", [this]()
		{
			TestBP = UE::UMGEditor::Tests::MakeEmptyWidgetBlueprintForTest(TEXT("WBP_ConnMapperTest_"), TestCounter);
			UButton* Button = TestBP->WidgetTree->ConstructWidget<UButton>(UButton::StaticClass(), TEXT("Btn"));
			TestBP->WidgetTree->RootWidget = Button;
			Button->bIsVariable = true;
			FKismetEditorUtilities::CompileBlueprint(TestBP);

			UEdGraph* EventGraph = TestBP->UbergraphPages.Num() > 0 ? ToRawPtr(TestBP->UbergraphPages[0]) : nullptr;
			TestNotNull(TEXT("EventGraph"), EventGraph);
			if (!EventGraph)
			{
				return;
			}

			UK2Node_VariableGet* ButtonGet = NewObject<UK2Node_VariableGet>(EventGraph);
			ButtonGet->VariableReference.SetSelfMember(TEXT("Btn"));
			ButtonGet->CreateNewGuid();
			EventGraph->AddNode(ButtonGet, /*bUserAction=*/false, /*bSelectNewNode=*/false);
			ButtonGet->AllocateDefaultPins();

			FMulticastDelegateProperty* OnClickedProperty = CastField<FMulticastDelegateProperty>(UButton::StaticClass()->FindPropertyByName(TEXT("OnClicked")));
			TestNotNull(TEXT("UButton::OnClicked exists"), OnClickedProperty);
			if (!OnClickedProperty)
			{
				return;
			}
			UK2Node_AddDelegate* AddDelegateNode = NewObject<UK2Node_AddDelegate>(EventGraph);
			AddDelegateNode->SetFromProperty(OnClickedProperty, /*bSelfContext=*/false, UButton::StaticClass());
			AddDelegateNode->CreateNewGuid();
			EventGraph->AddNode(AddDelegateNode, /*bUserAction=*/false, /*bSelectNewNode=*/false);
			AddDelegateNode->AllocateDefaultPins();

			UEdGraphPin* SelfPin = AddDelegateNode->FindPin(UEdGraphSchema_K2::PN_Self);
			TestNotNull(TEXT("AddDelegate has a self pin"), SelfPin);
			if (SelfPin)
			{
				SelfPin->MakeLinkTo(ButtonGet->GetValuePin());
			}

			const FWidgetConnectionMapResult Result = UWidgetBlueprintEditorSubsystem::Get()->GetWidgetConnectionMap(TestBP);

			const FWidgetConnectionEntry* Row = Result.Connections.FindByPredicate([](const FWidgetConnectionEntry& Entry)
			{
				return Entry.Kind == EWidgetConnectionKind::Delegate && Entry.Widget == TEXT("Btn") && Entry.ConnectionName == TEXT("OnClicked");
			});
			TestNotNull(TEXT("OnClicked delegate row found"), Row);
			if (!Row)
			{
				return;
			}
			TestTrue(TEXT("status is Connected"), Row->Status == EWidgetConnectionStatus::Connected);
		});

		It("a widget delegate with no listener reports Unconnected as its own disclosed, not-broken, outward dispatcher", [this]()
		{
			TestBP = UE::UMGEditor::Tests::MakeEmptyWidgetBlueprintForTest(TEXT("WBP_ConnMapperTest_"), TestCounter);
			UButton* Button = TestBP->WidgetTree->ConstructWidget<UButton>(UButton::StaticClass(), TEXT("Btn"));
			TestBP->WidgetTree->RootWidget = Button;

			const FWidgetConnectionMapResult Result = UWidgetBlueprintEditorSubsystem::Get()->GetWidgetConnectionMap(TestBP);

			const FWidgetConnectionEntry* Row = Result.Connections.FindByPredicate([](const FWidgetConnectionEntry& Entry)
			{
				return Entry.Kind == EWidgetConnectionKind::Delegate && Entry.Widget == TEXT("Btn") && Entry.ConnectionName == TEXT("OnClicked");
			});
			TestNotNull(TEXT("OnClicked delegate row found"), Row);
			if (!Row)
			{
				return;
			}
			TestTrue(TEXT("status is Unconnected"), Row->Status == EWidgetConnectionStatus::Unconnected);
			TestEqual(TEXT("declared-in names the searched scope"), Row->DeclaredIn, FString(TEXT("Widget's own graphs")));
		});
	});

	Describe("GetWidgetConnectionMap LegacyPropertyBinding rows", [this]()
	{
		It("a legacy property binding reports Connected", [this]()
		{
			TestBP = UE::UMGEditor::Tests::MakeEmptyWidgetBlueprintForTest(TEXT("WBP_ConnMapperTest_"), TestCounter);
			UTextBlock* Text = TestBP->WidgetTree->ConstructWidget<UTextBlock>(UTextBlock::StaticClass(), TEXT("Solo"));
			TestBP->WidgetTree->RootWidget = Text;

			FDelegateEditorBinding LegacyBinding;
			LegacyBinding.ObjectName = TEXT("Solo");
			LegacyBinding.PropertyName = TEXT("Text");
			LegacyBinding.FunctionName = TEXT("GetSoloText");
			LegacyBinding.Kind = EBindingKind::Function;
			TestBP->Bindings.Add(LegacyBinding);

			const FWidgetConnectionMapResult Result = UWidgetBlueprintEditorSubsystem::Get()->GetWidgetConnectionMap(TestBP);

			const FWidgetConnectionEntry* Row = Result.Connections.FindByPredicate([](const FWidgetConnectionEntry& Entry)
			{
				return Entry.Kind == EWidgetConnectionKind::LegacyPropertyBinding;
			});
			TestNotNull(TEXT("legacy property binding row found"), Row);
			if (!Row)
			{
				return;
			}
			TestEqual(TEXT("widget"), Row->Widget, FString(TEXT("Solo")));
			TestEqual(TEXT("connection name"), Row->ConnectionName, FString(TEXT("Text")));
			TestTrue(TEXT("status is Connected"), Row->Status == EWidgetConnectionStatus::Connected);
		});
	});

	Describe("GetWidgetConnectionMap cross-Kind invariants", [this]()
	{
		It("pre-sorts Unconnected/Misconfigured rows before Connected rows", [this]()
		{
			BuildMixedConnectionsWidget();

			const FWidgetConnectionMapResult Result = UWidgetBlueprintEditorSubsystem::Get()->GetWidgetConnectionMap(TestBP);
			TestTrue(TEXT("has at least one Connected row"), Result.ConnectedCount > 0);
			TestTrue(TEXT("has at least one Unconnected row"), Result.UnconnectedCount > 0);

			bool bSeenConnected = false;
			bool bOrderOk = true;
			for (const FWidgetConnectionEntry& Entry : Result.Connections)
			{
				if (Entry.Status == EWidgetConnectionStatus::Connected)
				{
					bSeenConnected = true;
				}
				else if (bSeenConnected)
				{
					bOrderOk = false;
					break;
				}
			}
			TestTrue(TEXT("all Unconnected/Misconfigured rows precede all Connected rows"), bOrderOk);
		});
	});

}

#endif // WITH_DEV_AUTOMATION_TESTS
