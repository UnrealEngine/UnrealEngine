// Copyright Epic Games, Inc. All Rights Reserved.

#if WITH_DEV_AUTOMATION_TESTS

#include "BlueprintDslTestFixture.h"
#include "BlueprintDslDocs.h"
#include "BlueprintDslShared.h"

#include "BlueprintActionDatabase.h"
#include "BlueprintEditorLibrary.h"
#include "GameFramework/InputSettings.h"
#include "InputCoreTypes.h"
#include "K2Node_AddComponent.h"
#include "K2Node_AddDelegate.h"
#include "K2Node_BaseAsyncTask.h"
#include "K2Node_CallDelegate.h"
#include "K2Node_ClearDelegate.h"
#include "K2Node_ComponentBoundEvent.h"
#include "K2Node_CreateDelegate.h"
#include "K2Node_Event.h"
#include "K2Node_InputAxisEvent.h"
#include "K2Node_InputKey.h"
#include "K2Node_MacroInstance.h"
#include "K2Node_Message.h"
#include "K2Node_RemoveDelegate.h"
#include "Kismet/KismetMathLibrary.h"
#include "Misc/Guid.h"

namespace BlueprintDslTest
{
	/** An Add Component node the editor makes when a component is dragged into a graph. The text
	 *  never creates one; it anchors the existing node by its template name. */
	void AddComponentNode(UBlueprint& Blueprint, const TCHAR* TemplateName)
	{
		UEdGraph* Graph = FBlueprintEditorUtils::FindEventGraph(&Blueprint);
		// The anchor id is the template pin's default, which the editor sets to the template's name.
		UStaticMeshComponent* Template = NewObject<UStaticMeshComponent>(
			Blueprint.GeneratedClass, FName(TemplateName), RF_ArchetypeObject | RF_Public);
		Blueprint.ComponentTemplates.Add(Template);
		UK2Node_AddComponent* Node = NewObject<UK2Node_AddComponent>(Graph);
		Node->FunctionReference.SetExternalMember(GET_FUNCTION_NAME_CHECKED(AActor, AddComponent), AActor::StaticClass());
		Node->TemplateType = UStaticMeshComponent::StaticClass();
		Graph->AddNode(Node, /*bFromUI*/ false, /*bSelectNewNode*/ false);
		Node->CreateNewGuid();
		Node->PostPlacedNewNode();
		Node->AllocateDefaultPins();
		Node->GetTemplateNamePinChecked()->DefaultValue = Template->GetName();
	}

	const TCHAR* const DeadAnchorDoc = TEXT(
		"(event `DslDeadAnchor`\n"
		"  (for _index (range 3)\n"
		"    (`KismetSystemLibrary.PrintString` (`KismetStringLibrary.Conv_BoolToString` (`KismetMathLibrary.Conv_IntToBool` _index)))))\n");
}

// Unity builds concatenate files; scoping keeps these using-directives out of later files.
namespace BlueprintDslRoundTripMembersTestScope
{

using namespace BlueprintDslTest;
using namespace UE::GraphDsl;

// Round trips for members, entries, parameters, delegates, components, input events, and macros.
BEGIN_DEFINE_SPEC(FBlueprintDslRoundTripMembersSpec, "GraphDsl.Blueprint.RoundTrip.Members", BlueprintDslTest::SpecFlags)
	FBlueprintFixtures Fixtures;

	// Axis mappings a case added to the input settings; AfterEach removes them. Mapping names are unique, so the project's own mappings are never touched.
	TArray<FInputAxisKeyMapping> AddedAxisMappings;
	void AddAxisMapping(const FName AxisName)
	{
		const FInputAxisKeyMapping Mapping(AxisName, EKeys::MouseX);
		GetMutableDefault<UInputSettings>()->AddAxisMapping(Mapping, /*bForceRebuildKeymaps*/ false);
		AddedAxisMappings.Add(Mapping);
	}
	void RemoveAddedAxisMappings()
	{
		if (AddedAxisMappings.IsEmpty())
		{
			return;
		}
		for (const FInputAxisKeyMapping& Mapping : AddedAxisMappings)
		{
			GetMutableDefault<UInputSettings>()->RemoveAxisMapping(Mapping, /*bForceRebuildKeymaps*/ false);
		}
		AddedAxisMappings.Reset();
		// A palette refresh while the mapping existed would otherwise keep listing it.
		FBlueprintActionDatabase::Get().RefreshClassActions(UK2Node_InputAxisEvent::StaticClass());
	}
END_DEFINE_SPEC(FBlueprintDslRoundTripMembersSpec)

void FBlueprintDslRoundTripMembersSpec::Define()
{
	Describe(TEXT("Members"), [this]()
	{
		AfterEach([this]()
		{
			Fixtures.Release();
			RemoveAddedAxisMappings();
		});

		FRoundTrip RoundTrip = MakeRoundTrip(Fixtures);

		const auto WholeGraph = [](UBlueprint& Blueprint) { ClearEventGraphs(Blueprint); };
		const auto WithDispatcher = [](UBlueprint& Blueprint) { AddOwnDispatcher(Blueprint, TEXT("DslOwnEvent")); };
		// The pre-existing entry nodes' identities, carried from a case's setup to its check.
		const TSharedRef<FGuid> PreexistingGuid = MakeShared<FGuid>();
		const TSharedRef<FGuid> PlainHandlerGuid = MakeShared<FGuid>();
		const auto WithDoubleIt = [](UBlueprint& Blueprint)
		{
			AddOwnFunction(Blueprint, TEXT("DslDoubleIt"), TEXT("Test"), { { TEXT("Value"), FloatType(), TEXT("5.0") } });
		};
		// An axis event names a mapping the input settings offer, so the case adds its own.
		const FString AxisName = FString::Printf(TEXT("DslMoveForward_%s"), *FGuid::NewGuid().ToString(EGuidFormats::Digits));
		const FString AxisEntry = TEXT("InputAxis|") + AxisName;
		// Parameter types spell as the pin type's display name.
		const FString DoubleItCanonical = TEXT(
			"(fn `DslDoubleIt`\n"
			"  (params (Value :type \"Float (double-precision)\" :default 5.0))\n"
			"  (`self.SetActorTickInterval` Value))\n");
		// The DELEGATES example of the dialect docs, which the case's check finds there verbatim.
		const FString DelegatesDocExample = TEXT(
			"(event `HandleDestroyed` :!signature `self.OnDestroyed`\n"
			"  (params (DestroyedActor :type \"Actor Object Reference\")))\n"
			"\n"
			"(event `self.ReceiveBeginPlay`\n"
			"  (add `self.OnDestroyed` (`|CreateDelegate` :!event `HandleDestroyed`)))\n");

		RoundTrip.RoundTripCases = {
			// Entries.
			{ TEXT("a print statement against the real palette"), TEXT(
				"(event `DslPrint`\n"
				"  (`KismetSystemLibrary.PrintString` \"hello\"))\n"), true, {}, {}, EntryScope(TEXT("DslPrint")) },

			{ TEXT("entries ordered by position and separated by blank lines"), TEXT(
				"(event `DslBar`)\n"
				"\n"
				"(event `DslFoo`)\n"), true, WholeGraph, {}, GraphScope() },

			/** A '|' is legal in an event's name and would read as an input family bare, so this
			 *  is the label shape that keeps the Custom| marker. */
			{ TEXT("a custom event whose name needs the marker"), TEXT(
				"(event `Custom|Dsl|Odd`\n"
				"  (`KismetSystemLibrary.PrintString` \"odd\"))\n"), true, {},
				[](FAutomationTestBase& Test, const FCaseResult& Result)
				{
					UK2Node_CustomEvent* Event = SoleNode<UK2Node_CustomEvent>(Test, *Result.Asset);
					Test.TestTrue(TEXT("the event keeps its piped name"), Event && Event->CustomFunctionName == FName(TEXT("Dsl|Odd")));
				},
				EntryScope(TEXT("Custom|Dsl|Odd")) },

			// Parameters are declared by the graph; (params ...) describes them.
			{ TEXT("a spaced event parameter name delimited in its declaration"), TEXT(
				"(event `DslWeapon`\n"
				"  (params (NewWeapon :type \"Object Object Reference\") (`New Weapon` :type \"Object Object Reference\")))\n"), true,
				[](UBlueprint& Blueprint)
				{
					ClearEventGraphs(Blueprint);
					AddCustomEvent(Blueprint, TEXT("DslWeapon"), { { TEXT("NewWeapon"), ObjectType() }, { TEXT("New Weapon"), ObjectType() } });
				},
				{}, GraphScope() },

			// Functions.
			{ TEXT("an fn's parameter types and defaults"), DoubleItCanonical, true, WithDoubleIt, {}, TEXT("DslDoubleIt") },

			{ TEXT("a terse parameter declaration canonicalized to the live signature"), TEXT(
				"(fn `DslDoubleIt` (params (Value))\n"
				"  (`self.SetActorTickInterval` Value))\n"), true, WithDoubleIt,
				[](FAutomationTestBase& Test, const FCaseResult& Result)
				{
					Test.TestTrue(TEXT("the terse declaration verifies clean"), Result.Warnings.IsEmpty());
				},
				TEXT("DslDoubleIt"), DoubleItCanonical },

			{ TEXT("a declaration disagreeing with the graph, which wins with warnings"), TEXT(
				"(fn `DslDoubleIt` (params (Value :type int :default 9.0))\n"
				"  (`self.SetActorTickInterval` Value))\n"), true, WithDoubleIt,
				[](FAutomationTestBase& Test, const FCaseResult& Result)
				{
					const FString Joined = FString::Join(Result.Warnings, TEXT("\n"));
					Test.TestEqual(TEXT("two warnings"), Result.Warnings.Num(), 2);
					Test.TestTrue(TEXT("type mismatch warned"),
						Joined.Contains(TEXT("(fn DslDoubleIt) parameter \"Value\" declares :type int but the entry has"), ESearchCase::CaseSensitive));
					Test.TestTrue(TEXT("default mismatch warned"),
						Joined.Contains(TEXT("declares :default 9.0 but the entry's default is 5.0"), ESearchCase::CaseSensitive));
				},
				TEXT("DslDoubleIt"), DoubleItCanonical },

			{ TEXT("a numerically equal :default across the Int/Float kinds"), TEXT(
				"(fn `DslDoubleIt` (params (Value :type \"Float (double-precision)\" :default 5))\n"
				"  (`self.SetActorTickInterval` Value))\n"), true, WithDoubleIt,
				[](FAutomationTestBase& Test, const FCaseResult& Result)
				{
					Test.TestTrue(TEXT("no spelling warning"), Result.Warnings.IsEmpty());
				},
				TEXT("DslDoubleIt"), DoubleItCanonical },

			{ TEXT("a stray declaration token warned about instead of ignored"), TEXT(
				"(fn `DslDoubleIt` (params (Value float))\n"
				"  (`self.SetActorTickInterval` Value))\n"), true, WithDoubleIt,
				[](FAutomationTestBase& Test, const FCaseResult& Result)
				{
					Test.TestEqual(TEXT("one warning"), Result.Warnings.Num(), 1);
					Test.TestTrue(TEXT("names the stray token"),
						Result.Warnings.Num() == 1 && Result.Warnings[0].Contains(TEXT("stray token float"), ESearchCase::CaseSensitive));
				},
				TEXT("DslDoubleIt"), DoubleItCanonical },

			{ TEXT("an empty (params) canonicalized away"), TEXT(
				"(event `DslNoParams` (params)\n"
				"  (`KismetSystemLibrary.PrintString` \"x\"))\n"), true, {},
				[](FAutomationTestBase& Test, const FCaseResult& Result)
				{
					Test.TestTrue(TEXT("no warnings"), Result.Warnings.IsEmpty());
				},
				EntryScope(TEXT("DslNoParams")), TEXT(
				"(event `DslNoParams`\n"
				"  (`KismetSystemLibrary.PrintString` \"x\"))\n") },

			// A default that equals the type's zero is omitted from the declaration.
			{ TEXT("parameter defaults through the zero-omission rule"), TEXT(
				"(fn `DslScale`\n"
				"  (params (Factor :type \"Float (double-precision)\" :default 5.0) (Count :type Integer) (Enabled :type Boolean :default true) (Target :type \"Object Object Reference\") (Label :type String :default \"hi\")))\n"), true,
				[](UBlueprint& Blueprint)
				{
					AddOwnFunction(Blueprint, TEXT("DslScale"), TEXT("Test"), {
						{ TEXT("Factor"), FloatType(), TEXT("5.0") },
						{ TEXT("Count"), IntType(), TEXT("0") },
						{ TEXT("Enabled"), BoolType(), TEXT("true") },
						{ TEXT("Target"), ObjectType() },
						{ TEXT("Label"), StringType(), TEXT("hi") } });
				},
				{}, TEXT("DslScale") },

			{ TEXT("multi-value returns"), TEXT(
				"(fn `DslPair`\n"
				"  (return 1 2))\n"), true,
				[](UBlueprint& Blueprint)
				{
					AddOwnFunction(Blueprint, TEXT("DslPair"), TEXT("Test"), {}, { { TEXT("A"), IntType() }, { TEXT("B"), IntType() } });
				},
				{}, TEXT("DslPair") },

			// A self reference resolves the categorized function on the skeleton, not the palette.
			{ TEXT("a self call spelled as a reference, category notwithstanding"), TEXT(
				"(event `DslSelfCall`\n"
				"  (`self.DslOwnFn`))\n"), true,
				[](UBlueprint& Blueprint) { AddOwnFunction(Blueprint, TEXT("DslOwnFn"), TEXT("Shared")); },
				[](FAutomationTestBase& Test, const FCaseResult& Result)
				{
					UK2Node_CallFunction* Call = SoleNode<UK2Node_CallFunction>(Test, *Result.Asset);
					Test.TestTrue(TEXT("the spawned call is self-context and targets the own function"),
						Call && Call->FunctionReference.IsSelfContext() && Call->FunctionReference.GetMemberName() == FName(TEXT("DslOwnFn")));
				},
				EntryScope(TEXT("DslSelfCall")) },

			// Dispatchers and delegates.
			{ TEXT("a self dispatcher call spelled as a reference"), TEXT(
				"(event `DslSelfDispatch`\n"
				"  (`self.DslOwnEvent`))\n"), true, WithDispatcher,
				[](FAutomationTestBase& Test, const FCaseResult& Result)
				{
					UK2Node_CallDelegate* Call = SoleNode<UK2Node_CallDelegate>(Test, *Result.Asset);
					Test.TestTrue(TEXT("the delegate call is built as the editor builds it and targets the own dispatcher"),
						Call && !Call->DelegateReference.IsSelfContext() && Call->DelegateReference.GetMemberName() == FName(TEXT("DslOwnEvent")));
				},
				EntryScope(TEXT("DslSelfDispatch")) },

			/** The add and remove verbs bind and unbind a same-graph handler over one reference. The
			 *  delegate wire makes the handler entry and the verbs' entry share nodes, so the case
			 *  reads the whole graph instead of one scoped entry. */
			{ TEXT("a handler added and removed with the delegate verbs"), TEXT(
				"(event `DslHandler`)\n"
				"\n"
				"(event `DslAddRemove`\n"
				"  (add `self.DslOwnEvent` (delegate `DslHandler`))\n"
				"  (remove `self.DslOwnEvent` (delegate `DslHandler`)))\n"), true,
				[](UBlueprint& Blueprint) { ClearEventGraphs(Blueprint); AddOwnDispatcher(Blueprint, TEXT("DslOwnEvent")); },
				[](FAutomationTestBase& Test, const FCaseResult& Result)
				{
					UK2Node_AddDelegate* Add = nullptr;
					UK2Node_RemoveDelegate* Remove = SoleNode<UK2Node_RemoveDelegate>(Test, *Result.Asset);
					for (UEdGraphNode* Node : PageNodes(*Result.Asset))
					{
						if (Node && Node->GetClass() == UK2Node_AddDelegate::StaticClass())
						{
							Add = Cast<UK2Node_AddDelegate>(Node);
						}
					}
					if (!Test.TestNotNull(TEXT("exactly one plain AddDelegate on the page"), Add) || !Remove)
					{
						return;
					}
					check(Add);
					Test.TestTrue(TEXT("the add targets the own dispatcher"),
						!Add->DelegateReference.IsSelfContext() && Add->DelegateReference.GetMemberName() == FName(TEXT("DslOwnEvent")));
					Test.TestTrue(TEXT("the remove targets the own dispatcher"),
						!Remove->DelegateReference.IsSelfContext() && Remove->DelegateReference.GetMemberName() == FName(TEXT("DslOwnEvent")));
				},
				GraphScope() },

			// The clear verb asks for the delegate node kind the plain reference cannot.
			{ TEXT("a dispatcher cleared with the clear verb"), TEXT(
				"(event `DslDispatchClear`\n"
				"  (clear `self.DslOwnEvent`))\n"), true, WithDispatcher,
				[](FAutomationTestBase& Test, const FCaseResult& Result)
				{
					UK2Node_ClearDelegate* Clear = SoleNode<UK2Node_ClearDelegate>(Test, *Result.Asset);
					Test.TestTrue(TEXT("the clear targets the own dispatcher"),
						Clear && !Clear->DelegateReference.IsSelfContext() && Clear->DelegateReference.GetMemberName() == FName(TEXT("DslOwnEvent")));
				},
				EntryScope(TEXT("DslDispatchClear")) },

			/** A Create Event node wraps the entry named by :!event. The wrap is by function name,
			 *  not by wire, so the whole page reads together and the label spells from the entry. */
			{ TEXT("a created delegate bound through the create-delegate token"), TEXT(
				"(event `DslWrapped`)\n"
				"\n"
				"(event `DslCreateBind`\n"
				"  (add `self.DslOwnEvent` (`|CreateDelegate` :!event `DslWrapped`)))\n"), true,
				[](UBlueprint& Blueprint) { ClearEventGraphs(Blueprint); AddOwnDispatcher(Blueprint, TEXT("DslOwnEvent")); },
				[](FAutomationTestBase& Test, const FCaseResult& Result)
				{
					UK2Node_CreateDelegate* Created = SoleNode<UK2Node_CreateDelegate>(Test, *Result.Asset);
					Test.TestTrue(TEXT("the node wraps the handler function"), Created && Created->GetFunctionName() == FName(TEXT("DslWrapped")));
				},
				GraphScope() },

			// A spaced event name reaches :!event delimited.
			{ TEXT("a created delegate over a spaced event name"), TEXT(
				"(event `On Foo`)\n"
				"\n"
				"(event `DslCreateSpaced`\n"
				"  (add `self.DslOwnEvent` (`|CreateDelegate` :!event `On Foo`)))\n"), true,
				[](UBlueprint& Blueprint) { ClearEventGraphs(Blueprint); AddOwnDispatcher(Blueprint, TEXT("DslOwnEvent")); },
				{}, GraphScope() },

			// An inherited engine dispatcher bound to a handler that borrows its signature.
			{ TEXT("the docs' delegates example"), DelegatesDocExample, true, WholeGraph,
				[DelegatesDocExample](FAutomationTestBase& Test, const FCaseResult& Result)
				{
					TArray<FString> Lines;
					DelegatesDocExample.ParseIntoArray(Lines, TEXT("\n"), /*InCullEmpty*/ false);
					for (FString& Line : Lines)
					{
						Line = Line.IsEmpty() ? Line : TEXT("    ") + Line;
					}
					Test.TestTrue(TEXT("the docs carry the example as written"),
						BlueprintDsl::UsageDocs().Contains(FString::Join(Lines, TEXT("\n")), ESearchCase::CaseSensitive));
					UK2Node_CreateDelegate* Created = SoleNode<UK2Node_CreateDelegate>(Test, *Result.Asset);
					UK2Node_AddDelegate* Add = SoleNode<UK2Node_AddDelegate>(Test, *Result.Asset);
					Test.TestTrue(TEXT("the node wraps the handler"), Created && Created->GetFunctionName() == FName(TEXT("HandleDestroyed")));
					Test.TestTrue(TEXT("the add targets the inherited dispatcher"), Add && Add->DelegateReference.GetMemberName() == FName(TEXT("OnDestroyed")));
				},
				GraphScope() },

			/** A bound event names its own component property and the delegate on that component's
			 *  class; the two-dot reference restores the binding. The terse declaration reads back
			 *  with the delegate's parameter types. */
			{ TEXT("a component bound event spelled as a member chain"), TEXT(
				"(event `self.DslMeshComp.OnComponentHit` (params (HitComponent) (OtherActor) (OtherComp) (NormalImpulse) (Hit))\n"
				"  (`self.K2_SetActorLocation` NormalImpulse))\n"), true,
				[](UBlueprint& Blueprint) { AddMeshComponent(Blueprint, TEXT("DslMeshComp")); },
				[](FAutomationTestBase& Test, const FCaseResult& Result)
				{
					UK2Node_ComponentBoundEvent* Bound = SoleNode<UK2Node_ComponentBoundEvent>(Test, *Result.Asset);
					if (!Bound)
					{
						return;
					}
					Test.TestEqual(TEXT("the node binds the component property"), Bound->ComponentPropertyName, FName(TEXT("DslMeshComp")));
					Test.TestEqual(TEXT("the node binds the hit delegate"), Bound->DelegatePropertyName, FName(TEXT("OnComponentHit")));
					Test.TestNotNull(TEXT("the binding resolves live"), Bound->GetTargetDelegateProperty());
				},
				EntryScope(TEXT("self.DslMeshComp.OnComponentHit")), TEXT(
				"(event `self.DslMeshComp.OnComponentHit`\n"
				"  (params (HitComponent :type \"PrimitiveComponent Object Reference\") (OtherActor :type \"Actor Object Reference\") (OtherComp :type \"PrimitiveComponent Object Reference\") (NormalImpulse :type \"Vector Structure\") (Hit :type \"HitResult Structure (by ref)\"))\n"
				"  (`self.K2_SetActorLocation` NormalImpulse))\n") },

			// Handler labels remain distinct while :!signature shares their parameter source.
			{ TEXT("two handler events borrowing one function's signature"), TEXT(
				"(event `DslCueAlpha` :!signature `self.ForceNetUpdate`\n"
				"  (`KismetSystemLibrary.PrintString` \"alpha\"))\n"
				"\n"
				"(event `DslCueBeta` :!signature `self.ForceNetUpdate`\n"
				"  (`KismetSystemLibrary.PrintString` \"beta\"))\n"), true, WholeGraph,
				[](FAutomationTestBase& Test, const FCaseResult& Result)
				{
					TMap<FName, UK2Node_Event*> Handlers;
					for (UEdGraphNode* Node : PageNodes(*Result.Asset))
					{
						UK2Node_Event* Event = Cast<UK2Node_Event>(Node);
						if (Event && !Event->CustomFunctionName.IsNone())
						{
							Handlers.Add(Event->CustomFunctionName, Event);
						}
					}
					for (const TCHAR* Label : { TEXT("DslCueAlpha"), TEXT("DslCueBeta") })
					{
						UK2Node_Event** Found = Handlers.Find(FName(Label));
						if (!Test.TestTrue(FString::Printf(TEXT("the handler %s exists"), Label), Found != nullptr))
						{
							continue;
						}
						check(Found);
						Test.TestFalse(FString::Printf(TEXT("%s overrides nothing"), Label), (*Found)->bOverrideFunction != 0);
						const UFunction* Signature = (*Found)->FindEventSignatureFunction();
						Test.TestTrue(FString::Printf(TEXT("%s borrows the named function"), Label),
							Signature && Signature->GetFName() == FName(TEXT("ForceNetUpdate")));
					}
				},
				GraphScope() },

			// A borrowed signature with a parameter: the pin and its (params ...) section round-trip.
			{ TEXT("a handler borrowing a parameterized signature"), TEXT(
				"(event `DslCueFancy` :!signature `self.SetOwner`\n"
				"  (params (NewOwner :type \"Actor Object Reference\"))\n"
				"  (`KismetSystemLibrary.PrintString` \"fancy\"))\n"), true, {},
				[](FAutomationTestBase& Test, const FCaseResult& Result)
				{
					for (UEdGraphNode* Node : PageNodes(*Result.Asset))
					{
						UK2Node_Event* Event = Cast<UK2Node_Event>(Node);
						if (Event && Event->CustomFunctionName == FName(TEXT("DslCueFancy")))
						{
							const UFunction* Signature = Event->FindEventSignatureFunction();
							Test.TestTrue(TEXT("the handler borrows SetOwner"), Signature && Signature->GetFName() == FName(TEXT("SetOwner")));
							Test.TestNotNull(TEXT("the borrowed parameter appears as an event pin"), Event->FindPin(FName(TEXT("NewOwner")), EGPD_Output));
							return;
						}
					}
					Test.AddError(TEXT("no handler node found"));
				},
				EntryScope(TEXT("DslCueFancy")) },

			// Input events.
			/** An input key entry owns one section per exec pin and spells its flags as keyword
			 *  arguments; unmentioned flags keep their defaults. */
			{ TEXT("an input key event with sections and a flag"), TEXT(
				"(event `Key|F5` :consume false\n"
				"  (params (Key :type \"Key Structure\"))\n"
				"  (:`Pressed`\n"
				"    (`KismetSystemLibrary.PrintString` \"down\"))\n"
				"  (:`Released`\n"
				"    (`KismetSystemLibrary.PrintString` \"up\")))\n"), true, {},
				[](FAutomationTestBase& Test, const FCaseResult& Result)
				{
					UK2Node_InputKey* KeyNode = SoleNode<UK2Node_InputKey>(Test, *Result.Asset);
					if (!KeyNode)
					{
						return;
					}
					Test.TestEqual(TEXT("the node binds the key"), KeyNode->InputKey.GetFName(), FName(TEXT("F5")));
					Test.TestFalse(TEXT("the consume flag applied"), (bool)KeyNode->bConsumeInput);
					Test.TestTrue(TEXT("unmentioned flags keep their defaults"), (bool)KeyNode->bOverrideParentBinding);
				},
				EntryScope(TEXT("Key|F5")) },

			// A pure value both sections read hoists ahead of them; the write accepts that order.
			{ TEXT("a hoisted pure bind preceding input sections"), TEXT(
				"(event `Key|LeftShift`\n"
				"  (params (Key :type \"Key Structure\"))\n"
				"  (bind _returnvalue (`KismetSystemLibrary.GetDisplayName` self))\n"
				"  (:`Pressed`\n"
				"    (`KismetSystemLibrary.PrintString` _returnvalue))\n"
				"  (:`Released`\n"
				"    (`KismetSystemLibrary.PrintString` _returnvalue)))\n"), true, {},
				[](FAutomationTestBase& Test, const FCaseResult& Result)
				{
					Test.TestEqual(TEXT("one shared pure node serves both sections"), CountCallsTo(*Result.Asset, TEXT("GetDisplayName")), 1);
				},
				EntryScope(TEXT("Key|LeftShift")) },

			// Sections that converge continue as trailing statements joined from every dangling end.
			{ TEXT("input sections converging on a shared statement"), TEXT(
				"(event `Key|SpaceBar`\n"
				"  (params (Key :type \"Key Structure\"))\n"
				"  (:`Pressed`\n"
				"    (`KismetSystemLibrary.PrintString` \"down\"))\n"
				"  (:`Released`\n"
				"    (`KismetSystemLibrary.PrintString` \"up\"))\n"
				"  (`KismetSystemLibrary.PrintString` \"either\"))\n"), true, {},
				[](FAutomationTestBase& Test, const FCaseResult& Result)
				{
					Test.TestEqual(TEXT("three print statements exist"), CountCallsTo(*Result.Asset, TEXT("PrintString")), 3);
				},
				EntryScope(TEXT("Key|SpaceBar")) },

			// An axis input has one exec output and therefore uses a plain entry body.
			{ TEXT("a legacy input axis event"), FString::Printf(TEXT(
				"(event `%s`\n"
				"  (params (AxisValue :type \"Float (single-precision)\"))\n"
				"  (`self.SetActorTickInterval` AxisValue))\n"), *AxisEntry), true,
				[this, AxisName](UBlueprint&) { AddAxisMapping(FName(*AxisName)); },
				[AxisName](FAutomationTestBase& Test, const FCaseResult& Result)
				{
					UK2Node_InputAxisEvent* AxisNode = SoleNode<UK2Node_InputAxisEvent>(Test, *Result.Asset);
					Test.TestTrue(TEXT("the node binds the axis name"), AxisNode && AxisNode->InputAxisName == FName(*AxisName));
				},
				EntryScope(*AxisEntry) },

			// Interfaces, macros, tasks.
			// A message permits a target that does not implement the interface statically.
			{ TEXT("an interface message spelled as a verb over the reference"), TEXT(
				"(event `DslMessage`\n"
				"  (message `CameraLensEffectInterface.GetPrimaryParticleComponent` self))\n"), true, {},
				[](FAutomationTestBase& Test, const FCaseResult& Result)
				{
					UK2Node_Message* Message = SoleNode<UK2Node_Message>(Test, *Result.Asset);
					Test.TestTrue(TEXT("the message targets the interface function"),
						Message && Message->FunctionReference.GetMemberName() == FName(TEXT("GetPrimaryParticleComponent")));
				},
				EntryScope(TEXT("DslMessage")) },

			// A standard macro is a graph of the engine's macro library, spelled as its reference.
			{ TEXT("a standard macro spelled as its library reference"), TEXT(
				"(event `DslMacro`\n"
				"  (`/Engine/EditorBlueprintResources/StandardMacros.Gate` true))\n"), true, {},
				[](FAutomationTestBase& Test, const FCaseResult& Result)
				{
					UK2Node_MacroInstance* Macro = SoleNode<UK2Node_MacroInstance>(Test, *Result.Asset);
					const UEdGraph* MacroGraph = Macro ? Macro->GetMacroGraph() : nullptr;
					Test.TestTrue(TEXT("the instance wraps the library's Gate graph"), MacroGraph && MacroGraph->GetFName() == FName(TEXT("Gate")));
				},
				EntryScope(TEXT("DslMacro")) },

			/** An async task node's identity is its factory function; the reference recreates the
			 *  registered task node, not a plain call to the BlueprintInternalUseOnly factory. */
			{ TEXT("an async task spelled as its factory reference"), TEXT(
				"(event `DslAsync`\n"
				"  (`AsyncTaskDownloadImage.DownloadImage` \"http://x\"))\n"), true, {},
				[](FAutomationTestBase& Test, const FCaseResult& Result)
				{
					UK2Node_BaseAsyncTask* Task = SoleNode<UK2Node_BaseAsyncTask>(Test, *Result.Asset);
					const UFunction* Factory = Task ? Task->GetFactoryFunction() : nullptr;
					Test.TestTrue(TEXT("the node wraps the factory"), Factory && Factory->GetFName() == FName(TEXT("DownloadImage")));
				},
				EntryScope(TEXT("DslAsync")) },

			// Function-local variables spell local.Name: reads are references, writes the set verb.
			{ TEXT("function-local variables spelled as local references"), TEXT(
				"(fn WithLocals\n"
				"  (set local.Counter \"x\")\n"
				"  (set `local.My Spaced` (local.Counter))\n"
				"  (KismetSystemLibrary.PrintString (`local.My Spaced`)))\n"), true,
				[](UBlueprint& Blueprint)
				{
					AddOwnFunction(Blueprint, TEXT("WithLocals"), TEXT("Test"));
					UEdGraph* Graph = FindFunctionGraph(Blueprint, TEXT("WithLocals"));
					FBlueprintEditorUtils::AddLocalVariable(&Blueprint, Graph, FName(TEXT("Counter")), StringType());
					FBlueprintEditorUtils::AddLocalVariable(&Blueprint, Graph, FName(TEXT("My Spaced")), StringType());
				},
				{}, TEXT("WithLocals"), TEXT(
				"(fn `WithLocals`\n"
				"  (set `local.Counter` \"x\")\n"
				"  (set `local.My Spaced` (`local.Counter`))\n"
				"  (`KismetSystemLibrary.PrintString` (`local.My Spaced`)))\n") },

			// Documents upsert: entries they omit stay, with a warning naming each one.
			{ TEXT("an omitted entry kept and warned about"), TEXT(
				"(event `Second`\n"
				"  (`KismetSystemLibrary.PrintString` \"second\"))\n"), true,
				[](UBlueprint& Blueprint) { ClearEventGraphs(Blueprint); WriteDoc(Blueprint, TEXT("(event DoThing\n\t(KismetSystemLibrary.PrintString \"hello\"))\n"), GraphScope()); },
				[](FAutomationTestBase& Test, const FCaseResult& Result)
				{
					Test.TestTrue(TEXT("kept warning"), Result.Warnings.ContainsByPredicate([](const FString& Warning)
					{
						return Warning.Contains(TEXT("DoThing")) && Warning.Contains(TEXT("kept"));
					}));
				},
				// Entries read in vertical order; the layout places the written entry above the kept one.
				GraphScope(), TEXT(
				"(event `Second`\n"
				"  (`KismetSystemLibrary.PrintString` \"second\"))\n"
				"\n"
				"(event `DoThing`\n"
				"  (`KismetSystemLibrary.PrintString` \"hello\"))\n") },

			{ TEXT("entries of graphs the document never routes to warned about too"), TEXT(
				"(event `DoThing`\n"
				"  (`KismetSystemLibrary.PrintString` \"hello\"))\n"), true,
				[](UBlueprint& Blueprint) { ClearEventGraphs(Blueprint); AddOwnFunction(Blueprint, TEXT("Orphaned"), TEXT("Test")); },
				[](FAutomationTestBase& Test, const FCaseResult& Result)
				{
					Test.TestTrue(TEXT("kept warning"), Result.Warnings.ContainsByPredicate([](const FString& Warning)
					{
						return Warning.Contains(TEXT("Orphaned")) && Warning.Contains(TEXT("kept"));
					}));
				},
				// Function graphs sort by internal name, and the construction script's is UserConstructionScript.
				FString(), TEXT(
				"(event `DoThing`\n"
				"  (`KismetSystemLibrary.PrintString` \"hello\"))\n"
				"\n"
				"(fn `Orphaned`)\n"
				"\n"
				"(fn `UserConstructionScript`)\n") },

			// Deletion is the explicit tombstone; the entry and its statements go, siblings stay.
			{ TEXT("an event deleted with the tombstone"), TEXT("(event Doomed :!delete)\n"), true,
				[](UBlueprint& Blueprint)
				{
					ClearEventGraphs(Blueprint);
					WriteDoc(Blueprint, TEXT("(event Doomed\n\t(KismetSystemLibrary.PrintString \"doomed\"))\n(event Kept\n\t(KismetSystemLibrary.PrintString \"kept\"))\n"), GraphScope());
				},
				[](FAutomationTestBase& Test, const FCaseResult& Result)
				{
					Test.TestTrue(TEXT("kept warning names the tombstone"), Result.Warnings.ContainsByPredicate([](const FString& Warning)
					{
						return Warning.Contains(TEXT("Kept")) && Warning.Contains(TEXT(":!delete"));
					}));
				},
				GraphScope(), TEXT(
				"(event `Kept`\n"
				"  (`KismetSystemLibrary.PrintString` \"kept\"))\n") },

			{ TEXT("a repeated tombstone warned about, changing nothing"), TEXT("(event Doomed :!delete)\n"), true,
				[](UBlueprint& Blueprint)
				{
					ClearEventGraphs(Blueprint);
					WriteDoc(Blueprint, TEXT("(event Kept\n\t(KismetSystemLibrary.PrintString \"kept\"))\n"), GraphScope());
				},
				[](FAutomationTestBase& Test, const FCaseResult& Result)
				{
					Test.TestTrue(TEXT("nothing to delete"), Result.Warnings.ContainsByPredicate([](const FString& Warning)
					{
						return Warning.Contains(TEXT("no (event) named 'Doomed' to delete"));
					}));
				},
				GraphScope(), TEXT(
				"(event `Kept`\n"
				"  (`KismetSystemLibrary.PrintString` \"kept\"))\n") },

			{ TEXT("a function graph deleted with the tombstone"), TEXT("(fn Doomed :!delete)\n"), true,
				[](UBlueprint& Blueprint) { ClearEventGraphs(Blueprint); AddOwnFunction(Blueprint, TEXT("Doomed"), TEXT("Test")); },
				{}, FString(), TEXT("(fn `UserConstructionScript`)\n") },

			// An entry-scoped write rebuilds that entry and leaves its siblings untouched.
			{ TEXT("an entry-scoped write leaving siblings alone"), TEXT(
				"(event `DoThing`\n"
				"  (`KismetSystemLibrary.PrintString` \"changed\"))\n"), true,
				[](UBlueprint& Blueprint)
				{
					ClearEventGraphs(Blueprint);
					WriteDoc(Blueprint, TEXT("(event DoThing\n\t(KismetSystemLibrary.PrintString \"hello\"))\n(event Other\n\t(KismetSystemLibrary.PrintString \"other\"))\n"), GraphScope());
				},
				[](FAutomationTestBase& Test, const FCaseResult& Result)
				{
					Test.TestEqual(TEXT("both statements remain"), CountCallsTo(*Result.Asset, TEXT("PrintString")), 2);
				},
				EntryScope(TEXT("DoThing")) },

			// Components.
			// The existing node is anchored by name; its live pins spell as keyword arguments.
			{ TEXT("an add-component node anchored by its template name"), TEXT(
				"(event `DslAnchor`\n"
				"  (bind _returnvalue (`AddComponent|Fx_smoke` :`bManualAttachment` true))\n"
				"  (`KismetSystemLibrary.PrintString` (`KismetSystemLibrary.GetDisplayName` _returnvalue)))\n"), true,
				[](UBlueprint& Blueprint) { ClearEventGraphs(Blueprint); AddComponentNode(Blueprint, TEXT("Fx_smoke")); },
				[](FAutomationTestBase& Test, const FCaseResult& Result)
				{
					const UK2Node_AddComponent* Node = SoleNode<UK2Node_AddComponent>(Test, *Result.Asset);
					const UEdGraphPin* Manual = Node ? Node->FindPin(FName(TEXT("bManualAttachment")), EGPD_Input) : nullptr;
					Test.TestTrue(TEXT("the keyword landed on the anchored node's pin"), Manual && Manual->DefaultValue == TEXT("true"));
				},
				GraphScope() },

			// An add-component node nothing runs, reading a value from inside a loop, keeps no old nodes alive.
			{ TEXT("a dead add-component node reading a loop value"), DeadAnchorDoc, true,
				[](UBlueprint& Blueprint)
				{
					ClearEventGraphs(Blueprint);
					WriteDoc(Blueprint, DeadAnchorDoc, GraphScope());
					AddComponentNode(Blueprint, TEXT("Fx_smoke"));
					UEdGraphPin* Value = nullptr;
					UEdGraphPin* Manual = nullptr;
					for (UEdGraphNode* Node : PageNodes(Blueprint))
					{
						UK2Node_CallFunction* Call = Cast<UK2Node_CallFunction>(Node);
						if (Call && Call->GetTargetFunction() && Call->GetTargetFunction()->GetFName() == FName(TEXT("Conv_IntToBool")))
						{
							Value = Call->GetReturnValuePin();
						}
						if (UK2Node_AddComponent* Add = Cast<UK2Node_AddComponent>(Node))
						{
							Manual = Add->FindPin(FName(TEXT("bManualAttachment")), EGPD_Input);
						}
					}
					ensureAlways(Value && Manual && GetDefault<UEdGraphSchema_K2>()->TryCreateConnection(Value, Manual));
				},
				[](FAutomationTestBase& Test, const FCaseResult& Result)
				{
					TSet<const UEdGraphNode*> Reached;
					TArray<const UEdGraphNode*> Stack;
					const auto IsExec = [](const UEdGraphPin* Pin, EEdGraphPinDirection Direction)
					{
						return Pin->Direction == Direction && Pin->PinType.PinCategory == UEdGraphSchema_K2::PC_Exec;
					};
					for (const UEdGraphNode* Node : PageNodes(*Result.Asset))
					{
						if (!Node->Pins.ContainsByPredicate([&IsExec](const UEdGraphPin* Pin) { return IsExec(Pin, EGPD_Input); }))
						{
							Stack.Add(Node);
						}
					}
					while (!Stack.IsEmpty())
					{
						const UEdGraphNode* Node = Stack.Pop();
						if (!Reached.Contains(Node))
						{
							Reached.Add(Node);
							for (const UEdGraphPin* Pin : Node->Pins)
							{
								if (IsExec(Pin, EGPD_Output))
								{
									for (const UEdGraphPin* Linked : Pin->LinkedTo)
									{
										Stack.Add(Linked->GetOwningNode());
									}
								}
							}
						}
					}
					for (const UEdGraphNode* Node : PageNodes(*Result.Asset))
					{
						Test.TestTrue(FString::Printf(TEXT("%s runs or is an anchor"), *Node->GetName()), Reached.Contains(Node) || Node->IsA<UK2Node_AddComponent>());
					}
				},
				GraphScope() },

			// Entries the library creates.
			// The library refuses a second node for an entry, so rewriting an entry that exists adopts its node.
			{ TEXT("an existing override entry adopted rather than created again"), TEXT(
				"(event `self.ReceiveBeginPlay`\n"
				"  (`KismetSystemLibrary.PrintString` \"begin\"))\n"), true,
				[PreexistingGuid](UBlueprint& Blueprint)
				{
					ClearEventGraphs(Blueprint);
					FString Error;
					UEdGraphNode* Existing = UE::BlueprintReferences::CreateEntryPoint(*FBlueprintEditorUtils::FindEventGraph(&Blueprint),
						TEXT("self.ReceiveBeginPlay"), FVector2D::ZeroVector, Error);
					ensureAlwaysMsgf(Existing, TEXT("%s"), *Error);
					*PreexistingGuid = Existing ? Existing->NodeGuid : FGuid();
				},
				[PreexistingGuid](FAutomationTestBase& Test, const FCaseResult& Result)
				{
					TArray<UK2Node_Event*> Overrides;
					for (UEdGraphNode* Node : PageNodes(*Result.Asset))
					{
						UK2Node_Event* Event = Cast<UK2Node_Event>(Node);
						if (Event && Event->bOverrideFunction && Event->EventReference.GetMemberName() == FName(TEXT("ReceiveBeginPlay")))
						{
							Overrides.Add(Event);
						}
					}
					if (Test.TestEqual(TEXT("one BeginPlay override"), Overrides.Num(), 1))
					{
						Test.TestTrue(TEXT("it is the node that existed before the write"), PreexistingGuid->IsValid() && Overrides[0]->NodeGuid == *PreexistingGuid);
					}
				},
				EntryScope(TEXT("self.ReceiveBeginPlay")) },

			// A call reads by its authored name, and writing that name back makes the same node.
			{ TEXT("a call to a function with a display name written by its authored name"), TEXT(
				"(event `DslMove`\n"
				"  (`self.K2_SetActorLocation` (1.0 2.0 3.0)))\n"), true, {},
				[](FAutomationTestBase& Test, const FCaseResult& Result)
				{
					UK2Node_CallFunction* Call = SoleNode<UK2Node_CallFunction>(Test, *Result.Asset);
					Test.TestTrue(TEXT("the call targets K2_SetActorLocation"),
						Call && Call->GetTargetFunction() && Call->GetTargetFunction()->GetFName() == GET_FUNCTION_NAME_CHECKED(AActor, K2_SetActorLocation));
				},
				EntryScope(TEXT("DslMove")) },

			// The modifiers are part of a key event's identity, so two chords of one key are two entries.
			{ TEXT("two key events that differ only by their modifiers"), TEXT(
				"(event `Key|Ctrl+F5`\n"
				"  (params (Key :type \"Key Structure\"))\n"
				"  (:`Pressed`\n"
				"    (`KismetSystemLibrary.PrintString` \"chord\")))\n"
				"\n"
				"(event `Key|F5`\n"
				"  (params (Key :type \"Key Structure\"))\n"
				"  (:`Pressed`\n"
				"    (`KismetSystemLibrary.PrintString` \"plain\")))\n"), true, WholeGraph,
				[](FAutomationTestBase& Test, const FCaseResult& Result)
				{
					int32 Chorded = 0;
					int32 Plain = 0;
					for (UEdGraphNode* Node : PageNodes(*Result.Asset))
					{
						if (const UK2Node_InputKey* KeyNode = Cast<UK2Node_InputKey>(Node))
						{
							Test.TestEqual(TEXT("both nodes bind F5"), KeyNode->InputKey.GetFName(), FName(TEXT("F5")));
							++(KeyNode->bControl ? Chorded : Plain);
						}
					}
					Test.TestEqual(TEXT("one Ctrl+F5 node"), Chorded, 1);
					Test.TestEqual(TEXT("one plain F5 node"), Plain, 1);
				},
				GraphScope() },

			// Operator sugar with a promotable form creates the promotable operator node, never a plain call.
			{ TEXT("promotable operator sugar creating promotable operator nodes"), TEXT(
				"(event `DslPromotable`\n"
				"  (`self.SetActorTickInterval` (/ (* (- (+ 1.0 2.0) 3.0) 4.0) 5.0))\n"
				"  (`KismetSystemLibrary.PrintString` (`KismetStringLibrary.Conv_BoolToString` (== 1 2)))\n"
				"  (`KismetSystemLibrary.PrintString` (`KismetStringLibrary.Conv_BoolToString` (!= 1 2)))\n"
				"  (`KismetSystemLibrary.PrintString` (`KismetStringLibrary.Conv_BoolToString` (< 1 2)))\n"
				"  (`KismetSystemLibrary.PrintString` (`KismetStringLibrary.Conv_BoolToString` (<= 1 2)))\n"
				"  (`KismetSystemLibrary.PrintString` (`KismetStringLibrary.Conv_BoolToString` (> 1 2)))\n"
				"  (`KismetSystemLibrary.PrintString` (`KismetStringLibrary.Conv_BoolToString` (>= 1 2))))\n"), true, {},
				[](FAutomationTestBase& Test, const FCaseResult& Result)
				{
					TSet<FName> Operations;
					for (UEdGraphNode* Node : PageNodes(*Result.Asset))
					{
						if (const UK2Node_PromotableOperator* Operator = Cast<UK2Node_PromotableOperator>(Node))
						{
							Operations.Add(Operator->GetOperationName());
						}
					}
					for (const TCHAR* Operation : { TEXT("Add"), TEXT("Subtract"), TEXT("Multiply"), TEXT("Divide"), TEXT("EqualEqual"),
						TEXT("NotEqual"), TEXT("Less"), TEXT("LessEqual"), TEXT("Greater"), TEXT("GreaterEqual") })
					{
						Test.TestTrue(FString::Printf(TEXT("a promotable %s node"), Operation), Operations.Contains(FName(Operation)));
					}
				},
				EntryScope(TEXT("DslPromotable")) },

			// Operator sugar with fixed overloads creates the authored function each one reads as.
			{ TEXT("fixed operator sugar creating its authored functions"), TEXT(
				"(event `DslFixedOps`\n"
				"  (`KismetSystemLibrary.PrintString` (`KismetStringLibrary.Conv_IntToString` (mod 7 3)))\n"
				"  (if (xor (and (`KismetMathLibrary.RandomBool`) (`KismetMathLibrary.RandomBool`)) (or (not (`KismetMathLibrary.RandomBool`)) (`KismetMathLibrary.RandomBool`)))\n"
				"    (`KismetSystemLibrary.PrintString` \"x\")))\n"), true, {},
				[](FAutomationTestBase& Test, const FCaseResult& Result)
				{
					for (const FName Function : { GET_FUNCTION_NAME_CHECKED(UKismetMathLibrary, Percent_IntInt), GET_FUNCTION_NAME_CHECKED(UKismetMathLibrary, BooleanAND),
						GET_FUNCTION_NAME_CHECKED(UKismetMathLibrary, BooleanOR), GET_FUNCTION_NAME_CHECKED(UKismetMathLibrary, BooleanXOR),
						GET_FUNCTION_NAME_CHECKED(UKismetMathLibrary, Not_PreBool) })
					{
						Test.TestEqual(FString::Printf(TEXT("one call to %s"), *Function.ToString()), CountCallsTo(*Result.Asset, *Function.ToString()), 1);
					}
				},
				EntryScope(TEXT("DslFixedOps")) },

			/** A custom event whose pins match an own dispatcher reads as that dispatcher's handler. It is
			 *  still the custom event the plain text describes, so text without :!signature edits it. */
			{ TEXT("a dispatcher handler written as the plain custom event it is"), TEXT(
				"(event `DslPlainHandler` (params (Damage))\n"
				"  (`KismetSystemLibrary.PrintString` \"hit\"))\n"), true,
				[PlainHandlerGuid](UBlueprint& Blueprint)
				{
					ClearEventGraphs(Blueprint);
					UBlueprintEditorLibrary::AddEventDispatcher(&Blueprint, TEXT("DslDied"));
					UBlueprintEditorLibrary::AddEventDispatcherParameter(&Blueprint, TEXT("DslDied"), TEXT("Damage"), IntType());
					UBlueprintEditorLibrary::CompileBlueprint(&Blueprint);
					FString Error;
					UEdGraphNode* Existing = UE::BlueprintReferences::CreateEntryPoint(*FBlueprintEditorUtils::FindEventGraph(&Blueprint),
						TEXT("Signature|self.DslDied|DslPlainHandler"), FVector2D::ZeroVector, Error);
					ensureAlwaysMsgf(Existing, TEXT("%s"), *Error);
					*PlainHandlerGuid = Existing ? Existing->NodeGuid : FGuid();
				},
				[PlainHandlerGuid](FAutomationTestBase& Test, const FCaseResult& Result)
				{
					const UEdGraphNode* Event = EventOf(*Result.Asset, TEXT("DslPlainHandler"));
					Test.TestTrue(TEXT("the custom event that existed before the write survives it"),
						Event && PlainHandlerGuid->IsValid() && Event->NodeGuid == *PlainHandlerGuid);
				},
				EntryScope(TEXT("DslPlainHandler")), TEXT(
				"(event `DslPlainHandler` :!signature `self.DslDied`\n"
				"  (params (Damage :type Integer))\n"
				"  (`KismetSystemLibrary.PrintString` \"hit\"))\n") },
		};

		RoundTrip.RefusedCases = {
			// Delegates.
			{ TEXT("a delegate reference to a missing event"), TEXT(
				"(event `DslBad`\n"
				"  (add `self.DslOwnEvent` (delegate `Nope`)))\n"), BlueprintDsl::ErrorCodes::UnknownDelegateEvent, FString(), WithDispatcher, EntryScope(TEXT("DslBad")) },

			{ TEXT("a delegate reference without an event"), TEXT(
				"(event `DslBad`\n"
				"  (add `self.DslOwnEvent` (delegate)))\n"), BlueprintDsl::ErrorCodes::MalformedDelegate, FString(), WithDispatcher, EntryScope(TEXT("DslBad")) },

			// A function lives in its own graph, and a delegate reference cannot cross graphs.
			{ TEXT("a delegate reference to a function"), TEXT(
				"(fn `DslOwnFn`)\n"
				"\n"
				"(event `DslBad`\n"
				"  (add `self.DslOwnEvent` (delegate `DslOwnFn`)))\n"), BlueprintDsl::ErrorCodes::UnknownDelegateEvent, TEXT("cannot cross graphs"),
				[](UBlueprint& Blueprint)
				{
					ClearEventGraphs(Blueprint);
					AddOwnFunction(Blueprint, TEXT("DslOwnFn"), TEXT("Test"));
					AddOwnDispatcher(Blueprint, TEXT("DslOwnEvent"));
				},
				FString() },

			// Invalid event metadata must fail because it determines the delegate target.
			{ TEXT("a non-name :!event"), TEXT(
				"(event `DslBad`\n"
				"  (add `self.DslOwnEvent` (`|CreateDelegate` :!event 42)))\n"), BlueprintDsl::ErrorCodes::MalformedMeta, TEXT(":!event"), WithDispatcher, EntryScope(TEXT("DslBad")) },

			// Entries and documents.
			{ TEXT("a local. spelling naming nothing, listing the graph's locals"), TEXT(
				"(fn WithLocals\n"
				"  (KismetSystemLibrary.PrintString (local.Nope)))\n"), NAME_None, TEXT("names no local variable"),
				[](UBlueprint& Blueprint)
				{
					AddOwnFunction(Blueprint, TEXT("WithLocals"), TEXT("Test"));
					FBlueprintEditorUtils::AddLocalVariable(&Blueprint, FindFunctionGraph(Blueprint, TEXT("WithLocals")), FName(TEXT("Counter")), StringType());
				},
				TEXT("WithLocals") },

			{ TEXT("a function the Blueprint lacks"), TEXT("(fn NoSuchFunction (params)\n  (return))\n"), NAME_None, TEXT("NoSuchFunction"), WholeGraph, FString() },

			// (fn X ...) must never route to a custom event named X.
			{ TEXT("a function head with only a same-named event to route to"), TEXT("(fn Twin (params)\n  (return))\n"), NAME_None, TEXT("Twin"),
				[](UBlueprint& Blueprint) { ClearEventGraphs(Blueprint); WriteDoc(Blueprint, TEXT("(event Twin\n\t(KismetSystemLibrary.PrintString \"event\"))\n"), GraphScope()); },
				FString() },

			{ TEXT("duplicate entry names, case-insensitively"), TEXT(
				"(event Dup\n  (KismetSystemLibrary.PrintString \"a\"))\n"
				"(event DUP\n  (KismetSystemLibrary.PrintString \"b\"))\n"), NAME_None, TEXT("duplicate"), WholeGraph, GraphScope() },

			{ TEXT("a tombstone beside the same entry"), TEXT(
				"(event Clash\n  (KismetSystemLibrary.PrintString \"x\"))\n"
				"(event Clash :!delete)\n"), NAME_None, TEXT("cannot both appear"), WholeGraph, GraphScope() },

			{ TEXT("an unknown graph scope"), TEXT("(event DoThing\n  (KismetSystemLibrary.PrintString \"hello\"))\n"), NAME_None, TEXT("NoSuchGraph"), WholeGraph, TEXT("NoSuchGraph") },

			// Scopes are non-empty names separated by '/', rejected before any graph is resolved.
			{ TEXT("a malformed scope spelling"), TEXT("(event DoThing\n  (KismetSystemLibrary.PrintString \"hello\"))\n"), NAME_None, TEXT("empty segment"), WholeGraph, TEXT("EventGraph/") },

			{ TEXT("a literal entry name"), TEXT(
				"(event 42\n"
				"  (`KismetSystemLibrary.PrintString` \"x\"))\n"), BlueprintDsl::ErrorCodes::InvalidDocumentName, TEXT("got: 42"), WholeGraph, FString() },

			{ TEXT("a top-level literal"), TEXT("42\n"), BlueprintDsl::ErrorCodes::UnknownTopLevelForm, FString(), WholeGraph, FString() },

			{ TEXT("an unknown top-level head"), TEXT("(nope Foo)\n"), BlueprintDsl::ErrorCodes::UnknownTopLevelForm, TEXT("nope"), WholeGraph, FString() },

			// Parameters.
			{ TEXT("a declared parameter the entry lacks"), TEXT(
				"(fn `DslDoubleIt` (params (Nope))\n"
				"  (`KismetSystemLibrary.PrintString` \"x\"))\n"), BlueprintDsl::ErrorCodes::UnknownParameter, TEXT("[Nope]"), WithDoubleIt, TEXT("DslDoubleIt") },

			{ TEXT("duplicate parameter declarations"), TEXT(
				"(event `DslBad` (params (A) (A))\n"
				"  (`KismetSystemLibrary.PrintString` \"x\"))\n"), BlueprintDsl::ErrorCodes::DuplicateParam, TEXT("\"A\""), {}, EntryScope(TEXT("DslBad")) },

			{ TEXT("a (params ...) that is not the leading section"), TEXT(
				"(event `DslBad`\n"
				"  (`KismetSystemLibrary.PrintString` \"x\")\n"
				"  (params (A)))\n"), BlueprintDsl::ErrorCodes::ParamsMisplaced, FString(), {}, EntryScope(TEXT("DslBad")) },

			{ TEXT("a literal parameter declaration"), TEXT(
				"(event `DslBad`\n"
				"  (params 42))\n"), BlueprintDsl::ErrorCodes::MalformedParamDecl, TEXT("got: 42"), {}, EntryScope(TEXT("DslBad")) },

			// Signatures.
			// A signature that resolves to no function refuses; a handler cannot invent its own pins.
			{ TEXT("an entry whose :!signature names no function"), TEXT(
				"(event `DslCueBogus` :!signature `Bogus.Function`\n"
				"  (`KismetSystemLibrary.PrintString` \"nope\"))\n"), NAME_None, TEXT("Bogus"), {}, EntryScope(TEXT("DslCueBogus")) },

			// An event returns nothing; a borrowed signature with a return value refuses at write time.
			{ TEXT("a :!signature whose function has an output"), TEXT(
				"(event `DslCueReturns` :!signature `GameplayStatics.GetObjectClass`\n"
				"  (`KismetSystemLibrary.PrintString` \"nope\"))\n"), NAME_None, TEXT("cannot return values"), {}, EntryScope(TEXT("DslCueReturns")) },

			// A callable function that no Blueprint can override heads no entry.
			{ TEXT("an event head naming a callable function that is no event"), TEXT(
				"(event `Actor.ForceNetUpdate`\n"
				"  (`KismetSystemLibrary.PrintString` \"nope\"))\n"), NAME_None, TEXT("not overridable"), {}, EntryScope(TEXT("Actor.ForceNetUpdate")) },

			// The ownership rule applies when the borrowed function is overridable; no Tick node exists to adopt.
			{ TEXT("the override spelling of an overridable event a handler borrows"), TEXT(
				"(event `self.ReceiveTick`\n"
				"  (`KismetSystemLibrary.PrintString` \"nope\"))\n"), NAME_None, TEXT("DslCueTicker"),
				[](UBlueprint& Blueprint)
				{
					ClearEventGraphs(Blueprint);
					WriteDoc(Blueprint, TEXT(
						"(event `DslCueTicker` :!signature `self.ReceiveTick`\n"
						"  (`KismetSystemLibrary.PrintString` \"tick\"))\n"), EntryScope(TEXT("DslCueTicker")));
				},
				EntryScope(TEXT("self.ReceiveTick")) },

			// Components.
			{ TEXT("a positional argument on an anchored node"), TEXT(
				"(event `DslBad`\n"
				"  (`AddComponent|Fx_smoke` 5))\n"), BlueprintDsl::ErrorCodes::NodeRefTakesKeywordsOnly, FString(),
				[](UBlueprint& Blueprint) { ClearEventGraphs(Blueprint); AddComponentNode(Blueprint, TEXT("Fx_smoke")); }, FString() },

			{ TEXT("a second statement for one add-component node"), TEXT(
				"(event `DslBad`\n"
				"  (`AddComponent|Fx_smoke`)\n"
				"  (`AddComponent|Fx_smoke`))\n"), BlueprintDsl::ErrorCodes::AddComponentExhausted, FString(),
				[](UBlueprint& Blueprint) { ClearEventGraphs(Blueprint); AddComponentNode(Blueprint, TEXT("Fx_smoke")); }, FString() },

			// References.
			// A display name is not a reference; the refusal names the authored one it stands for.
			{ TEXT("a call spelled by its function's display name"), TEXT(
				"(event `DslBad`\n"
				"  (`self.SetActorLocation` (1.0 2.0 3.0)))\n"), NAME_None, TEXT("K2_SetActorLocation"), {}, EntryScope(TEXT("DslBad")) },

			// A reference that resolves to nothing lists the palette's references that contain it.
			{ TEXT("a misspelled reference, answered with the references like it"), TEXT(
				"(event `DslBad`\n"
				"  (`KismetSystemLibrary.PrintStrin` \"x\"))\n"), NAME_None, TEXT("`KismetSystemLibrary.PrintString`"), {}, EntryScope(TEXT("DslBad")) },

			// A dispatcher handler carries its own name, so the dispatcher alone heads no entry.
			{ TEXT("an event head naming a dispatcher without a handler name"), TEXT(
				"(event `self.DslOwnEvent`\n"
				"  (`KismetSystemLibrary.PrintString` \"x\"))\n"), NAME_None, TEXT(":!signature `self.DslOwnEvent`"), WithDispatcher, EntryScope(TEXT("self.DslOwnEvent")) },
		};

		RoundTrip.Register(*this);
	});
}
} // namespace BlueprintDslRoundTripMembersTestScope

#endif // WITH_DEV_AUTOMATION_TESTS
