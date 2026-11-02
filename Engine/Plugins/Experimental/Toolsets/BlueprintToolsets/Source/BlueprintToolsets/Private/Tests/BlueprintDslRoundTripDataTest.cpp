// Copyright Epic Games, Inc. All Rights Reserved.

#if WITH_DEV_AUTOMATION_TESTS

#include "BlueprintDslTestFixture.h"
#include "BlueprintDslShared.h"

#include "Components/InstancedStaticMeshComponent.h"
#include "GameFramework/Character.h"
#include "K2Node_BreakStruct.h"
#include "K2Node_CastByteToEnum.h"
#include "K2Node_ClassDynamicCast.h"
#include "K2Node_DynamicCast.h"
#include "K2Node_EnumLiteral.h"
#include "K2Node_GetClassDefaults.h"
#include "K2Node_GetSubsystem.h"
#include "K2Node_MakeArray.h"
#include "K2Node_MakeMap.h"
#include "K2Node_Select.h"
#include "K2Node_SetFieldsInStruct.h"
#include "K2Node_VariableSet.h"
#include "Misc/DefaultValueHelper.h"

// Unity builds concatenate files; scoping keeps these using-directives out of later files.
namespace BlueprintDslRoundTripDataTestScope
{

using namespace BlueprintDslTest;
using namespace UE::GraphDsl;

// Round trips for values, bindings, outputs, wildcard types, structs, selects, and stale reads.
BEGIN_DEFINE_SPEC(FBlueprintDslRoundTripDataSpec, "GraphDsl.Blueprint.RoundTrip.Data", BlueprintDslTest::SpecFlags)
	FBlueprintFixtures Fixtures;
END_DEFINE_SPEC(FBlueprintDslRoundTripDataSpec)

void FBlueprintDslRoundTripDataSpec::Define()
{
	Describe(TEXT("Data"), [this]()
	{
		AfterEach([this]() { Fixtures.Release(); });

		FRoundTrip RoundTrip = MakeRoundTrip(Fixtures);

		const auto WholeGraph = [](UBlueprint& Blueprint) { ClearEventGraphs(Blueprint); };
		const auto WithBounds = [](UBlueprint& Blueprint) { AddBoundsFunction(Blueprint); };
		const auto WholeGraphWithBounds = [](UBlueprint& Blueprint) { ClearEventGraphs(Blueprint); AddBoundsFunction(Blueprint); };
		// Arrays of a pawn class and of a character class, which share Pawn, and an Actor array.
		const auto WithActorArrays = [](UBlueprint& Blueprint)
		{
			ClearEventGraphs(Blueprint);
			for (const TPair<const TCHAR*, UClass*>& Var : { TPair<const TCHAR*, UClass*>(TEXT("DslPawns"), APawn::StaticClass()),
				TPair<const TCHAR*, UClass*>(TEXT("DslCharacters"), ACharacter::StaticClass()), TPair<const TCHAR*, UClass*>(TEXT("DslActors"), AActor::StaticClass()) })
			{
				FEdGraphPinType Type = PinType(UEdGraphSchema_K2::PC_Object, Var.Value);
				Type.ContainerType = EPinContainerType::Array;
				FBlueprintEditorUtils::AddMemberVariable(&Blueprint, Var.Key, Type);
			}
		};
		const auto WithStopEvent = [](UBlueprint& Blueprint)
		{
			ClearEventGraphs(Blueprint);
			AddCustomEvent(Blueprint, TEXT("DslOnStop"), { { TEXT("Hit"), VectorType() } });
		};
		const auto WithReadyEvent = [](UBlueprint& Blueprint)
		{
			ClearEventGraphs(Blueprint);
			AddCustomEvent(Blueprint, TEXT("DslOnStop"), { { TEXT("Ready"), BoolType() } });
		};
		const auto WithKeptEvent = [](UBlueprint& Blueprint)
		{
			AddCustomEvent(Blueprint, TEXT("DslKept"), { { TEXT("Hit"), VectorType() } });
		};
		const auto WithStructReturns = [](UBlueprint& Blueprint)
		{
			AddOwnFunction(Blueprint, TEXT("DslShape"), TEXT("Test"), {},
				{ { TEXT("Ok"), BoolType() }, { TEXT("Xform"), StructType(TBaseStructure<FTransform>::Get()) }, { TEXT("Count"), IntType() } });
		};
		const auto WithTrailingStructReturn = [](UBlueprint& Blueprint)
		{
			AddOwnFunction(Blueprint, TEXT("DslShape"), TEXT("Test"), {},
				{ { TEXT("Ok"), BoolType() }, { TEXT("Xform"), StructType(TBaseStructure<FTransform>::Get()) } });
		};
		const auto WithTarget = [](UBlueprint& Blueprint) { AddVariable(Blueprint, TEXT("DslTarget"), ObjectType(AActor::StaticClass())); };

		RoundTrip.RoundTripCases = {
			// Binds and hoisting.
			{ TEXT("a hoisted pure bind reused twice"), TEXT(
				"(event `DslHoist`\n"
				"  (bind _returnvalue (`KismetMathLibrary.MakeVector` 1.0 2.0 3.0))\n"
				"  (`self.K2_SetActorLocation` _returnvalue)\n"
				"  (`self.K2_SetActorLocation` _returnvalue))\n"), true, {}, {}, EntryScope(TEXT("DslHoist")) },

			{ TEXT("colliding hoist names suffixed through the core uniquify rule"), TEXT(
				"(event `DslHoistTwo`\n"
				"  (bind _returnvalue (`KismetMathLibrary.MakeVector` 1.0 2.0 3.0))\n"
				"  (bind _returnvalue_2 (`KismetMathLibrary.MakeVector` 4.0 5.0 6.0))\n"
				"  (`self.K2_SetActorLocation` _returnvalue)\n"
				"  (`self.K2_SetActorLocation` _returnvalue)\n"
				"  (`self.K2_SetActorLocation` _returnvalue_2)\n"
				"  (`self.K2_SetActorLocation` _returnvalue_2))\n"), true, {}, {}, EntryScope(TEXT("DslHoistTwo")) },

			// Sibling continuations share a binding scope, so temporary names must be unique.
			{ TEXT("temporary names kept unique across sibling continuations"), TEXT(
				"(event `DslSiblingTmp`\n"
				"  (`|ExecutionSequence`\n"
				"    (:`then_0`\n"
				"      (bind rv (`self.DslBounds`))\n"
				"      (`self.K2_SetActorLocation` rv))\n"
				"    (:`then_1`\n"
				"      (bind rv2 (`self.DslBounds`))\n"
				"      (`self.K2_SetActorLocation` rv2))))\n"), true, WithBounds, {}, EntryScope(TEXT("DslSiblingTmp")), TEXT(
				"(event `DslSiblingTmp`\n"
				"  (`|ExecutionSequence`\n"
				"    (:`then_0`\n"
				"      (bind _origin (`self.DslBounds`))\n"
				"      (`self.K2_SetActorLocation` _origin))\n"
				"    (:`then_1`\n"
				"      (bind _origin_2 (`self.DslBounds`))\n"
				"      (`self.K2_SetActorLocation` _origin_2))))\n") },

			// A shared pure value reading a statement's output binds once, after that statement.
			{ TEXT("a shared pure value reading an impure output binds once"), TEXT(
				"(event `DslTainted`\n"
				"  (bind rv (`self.DslBounds`))\n"
				"  (bind len (`KismetMathLibrary.VSize` rv))\n"
				"  (`self.SetActorTickInterval` len)\n"
				"  (`self.SetActorTickInterval` len))\n"), true, WithBounds, {}, EntryScope(TEXT("DslTainted")), TEXT(
				"(event `DslTainted`\n"
				"  (bind _origin (`self.DslBounds`))\n"
				"  (bind _returnvalue (`KismetMathLibrary.VSize` _origin))\n"
				"  (`self.SetActorTickInterval` _returnvalue)\n"
				"  (`self.SetActorTickInterval` _returnvalue))\n") },

			// A value read once stays inline.
			{ TEXT("a pure value reading an impure output once stays inline"), TEXT(
				"(event `DslTaintedOnce`\n"
				"  (bind _origin (`self.DslBounds`))\n"
				"  (`self.SetActorTickInterval` (`KismetMathLibrary.VSize` _origin))\n"
				"  (`self.SetActorTickInterval` 1.0))\n"), true, WithBounds, {}, EntryScope(TEXT("DslTaintedOnce")) },

			// Both branch arms read the value, so it binds before the branch where both can see it.
			{ TEXT("a shared pure value read by both branch arms binds before the branch"), TEXT(
				"(event `DslTaintedArms`\n"
				"  (bind _origin (`self.DslBounds`))\n"
				"  (bind _returnvalue (`KismetMathLibrary.VSize` _origin))\n"
				"  (if (`KismetMathLibrary.RandomBool`)\n"
				"    (`self.SetActorTickInterval` _returnvalue)\n"
				"    (else\n"
				"      (`self.SetActorTickInterval` _returnvalue))))\n"), true, WithBounds, {}, EntryScope(TEXT("DslTaintedArms")) },

			// A value reading the loop index binds inside the loop body, where the index exists.
			{ TEXT("a shared pure value reading a loop index binds in the body"), TEXT(
				"(event `DslTaintedLoop`\n"
				"  (for _index (range 5)\n"
				"    (bind _returnvalue (`KismetStringLibrary.Conv_IntToString` _index))\n"
				"    (`KismetSystemLibrary.PrintString` _returnvalue)\n"
				"    (`KismetSystemLibrary.PrintString` _returnvalue)))\n"), true, {}, {}, EntryScope(TEXT("DslTaintedLoop")) },

			// Two outputs of one pure node, read by different statements, bind together.
			{ TEXT("two outputs of a pure node reading an impure output bind together"), TEXT(
				"(event `DslTaintedGrouped`\n"
				"  (bind _origin (`self.DslBounds`))\n"
				"  (bind (_remainder _returnvalue) (`KismetMathLibrary.FMod` (`KismetMathLibrary.VSize` _origin) 2.0))\n"
				"  (`self.SetActorTickInterval` _remainder)\n"
				"  (`self.SetActorTickInterval` (`KismetMathLibrary.Conv_IntToDouble` _returnvalue)))\n"), true, WithBounds, {}, EntryScope(TEXT("DslTaintedGrouped")) },

			// One non-first output read once stays inline under its selector.
			{ TEXT("a single non-first output of a pure node reading an impure output stays inline"), TEXT(
				"(event `DslTaintedSelect`\n"
				"  (bind _origin (`self.DslBounds`))\n"
				"  (`KismetSystemLibrary.PrintString` (`KismetStringLibrary.Conv_IntToString` (`.ReturnValue` (`KismetMathLibrary.FMod` (`KismetMathLibrary.VSize` _origin) 2.0)))))\n"),
				true, WithBounds, {}, EntryScope(TEXT("DslTaintedSelect")) },

			// Two pins of one call read the value; one node must feed both, or a random value would differ.
			{ TEXT("a shared pure value read by two pins of one call binds once"), TEXT(
				"(event `DslTaintedPins`\n"
				"  (bind _origin (`self.DslBounds`))\n"
				"  (bind _returnvalue (* (`KismetMathLibrary.VSize` _origin) (`KismetMathLibrary.RandomFloat`)))\n"
				"  (`self.K2_SetActorLocation` (`KismetMathLibrary.MakeVector` _returnvalue _returnvalue)))\n"), true, WithBounds, {}, EntryScope(TEXT("DslTaintedPins")) },

			// A read in the then arm and another after the branch bind before the branch.
			{ TEXT("a shared pure value read in a branch arm and after it binds before the branch"), TEXT(
				"(event `DslTaintedJoin`\n"
				"  (bind _origin (`self.DslBounds`))\n"
				"  (bind _returnvalue (`KismetMathLibrary.VSize` _origin))\n"
				"  (if (`KismetMathLibrary.RandomBool`)\n"
				"    (`self.SetActorTickInterval` _returnvalue))\n"
				"  (`self.SetActorTickInterval` _returnvalue))\n"), true, WithBounds, {}, EntryScope(TEXT("DslTaintedJoin")) },

			// An elif condition and the else arm read the value, so it binds before the branch.
			{ TEXT("a shared pure value read by an elif condition and the else arm binds before the branch"), TEXT(
				"(event `DslTaintedElif`\n"
				"  (bind _origin (`self.DslBounds`))\n"
				"  (bind _returnvalue (`KismetMathLibrary.VSize` _origin))\n"
				"  (if (`KismetMathLibrary.RandomBool`)\n"
				"    (`KismetSystemLibrary.PrintString` \"a\")\n"
				"    (elif (> _returnvalue 1.0)\n"
				"      (`KismetSystemLibrary.PrintString` \"b\")\n"
				"      (else\n"
				"        (`self.SetActorTickInterval` _returnvalue)))))\n"), true, WithBounds, {}, EntryScope(TEXT("DslTaintedElif")) },

			// A value read only inside a loop but produced before it binds before the loop.
			{ TEXT("a shared pure value read in a loop body binds before the loop"), TEXT(
				"(event `DslTaintedOuterLoop`\n"
				"  (bind _origin (`self.DslBounds`))\n"
				"  (bind _returnvalue (`KismetMathLibrary.VSize` _origin))\n"
				"  (for _ (range 5)\n"
				"    (`self.SetActorTickInterval` _returnvalue)\n"
				"    (`self.SetActorTickInterval` _returnvalue)))\n"), true, WithBounds, {}, EntryScope(TEXT("DslTaintedOuterLoop")) },

			// A bind in one sequence arm stays visible in the next, which reuses the name.
			{ TEXT("a shared pure value bound in one sequence arm reused by the next"), TEXT(
				"(event `DslTaintedSequence`\n"
				"  (`|ExecutionSequence`\n"
				"    (:`then_0`\n"
				"      (bind _origin (`self.DslBounds`))\n"
				"      (bind _returnvalue (`KismetMathLibrary.VSize` _origin))\n"
				"      (`self.SetActorTickInterval` _returnvalue)\n"
				"      (`self.SetActorTickInterval` _returnvalue))\n"
				"    (:`then_1`\n"
				"      (`self.SetActorTickInterval` _returnvalue))))\n"), true, WithBounds, {}, EntryScope(TEXT("DslTaintedSequence")) },

			/** A shared value under two other shared values binds once, ahead of both. Each binds
			 *  before the first statement that reads it. */
			{ TEXT("nested shared pure values reading an impure output bind once each"), TEXT(
				"(event `DslTaintedNested`\n"
				"  (bind _origin (`self.DslBounds`))\n"
				"  (bind _returnvalue (`KismetMathLibrary.VSize` _origin))\n"
				"  (bind _returnvalue_2 (* _returnvalue 2.0))\n"
				"  (`self.SetActorTickInterval` _returnvalue_2)\n"
				"  (bind _returnvalue_3 (+ _returnvalue 1.0))\n"
				"  (`self.SetActorTickInterval` _returnvalue_3)\n"
				"  (`self.SetActorTickInterval` _returnvalue_2)\n"
				"  (`self.SetActorTickInterval` _returnvalue_3))\n"), true, WithBounds, {}, EntryScope(TEXT("DslTaintedNested")) },

			// A multi-output impure call binds every output the text needs, in pin order.
			{ TEXT("a grouped bind over a multi-output statement"), TEXT(
				"(event `DslGroupedBind`\n"
				"  (bind (_origin _boxextent) (`self.DslBounds`))\n"
				"  (`self.K2_SetActorLocation` _boxextent))\n"), true, WithBounds, {}, EntryScope(TEXT("DslGroupedBind")) },

			// Output selection. A selected non-first output reads back as a grouped bind, named from the pins.
			{ TEXT("a non-first output selected by pin name"), TEXT(
				"(event `DslPinSelect`\n"
				"  (`KismetSystemLibrary.PrintString` (`KismetStringLibrary.Conv_IntToString` (`.ReturnValue` (`KismetMathLibrary.FMod` 5.0 2.0)))))\n"), true, {}, {},
				EntryScope(TEXT("DslPinSelect")), TEXT(
				"(event `DslPinSelect`\n"
				"  (bind (_remainder _returnvalue) (`KismetMathLibrary.FMod` 5.0 2.0))\n"
				"  (`KismetSystemLibrary.PrintString` (`KismetStringLibrary.Conv_IntToString` _returnvalue)))\n") },

			{ TEXT("a first-output selection canonicalized to the plain call"), TEXT(
				"(event `DslPinSelectFirst`\n"
				"  (`self.SetActorTickInterval` (`.Remainder` (`KismetMathLibrary.FMod` 5.0 2.0))))\n"), true, {}, {}, EntryScope(TEXT("DslPinSelectFirst")), TEXT(
				"(event `DslPinSelectFirst`\n"
				"  (`self.SetActorTickInterval` (`KismetMathLibrary.FMod` 5.0 2.0)))\n") },

			{ TEXT("a break chain canonicalized to the component sugar"), TEXT(
				"(event `DslBreakChain`\n"
				"  (bind (_x _y) (`KismetMathLibrary.BreakVector` (`KismetMathLibrary.MakeVector` 1.0 2.0 3.0)))\n"
				"  (`self.SetActorTickInterval` _y))\n"), true, {}, {}, EntryScope(TEXT("DslBreakChain")), TEXT(
				"(event `DslBreakChain`\n"
				"  (`self.SetActorTickInterval` (.y (`KismetMathLibrary.MakeVector` 1.0 2.0 3.0))))\n") },

			/** Modulo has no promotable node: the operand types pick the Percent overload, and every
			 *  overload reads back as mod. A single component read spells as .x. */
			{ TEXT("modulo and component access as sugar"), TEXT(
				"(event `DslSugar`\n"
				"  (set `self.DslChoice` (mod (`self.DslChoice`) 3))\n"
				"  (`self.SetActorTickInterval` (mod (.x (`self.K2_GetActorLocation`)) 2.0)))\n"), true,
				[](UBlueprint& Blueprint) { AddChoiceVariable(Blueprint); },
				[](FAutomationTestBase& Test, const FCaseResult& Result)
				{
					Test.TestEqual(TEXT("an int operand picks the int modulo"), CountCallsTo(*Result.Asset, TEXT("Percent_IntInt")), 1);
					Test.TestEqual(TEXT("a real operand picks the float modulo"), CountCallsTo(*Result.Asset, TEXT("Percent_FloatFloat")), 1);
				},
				EntryScope(TEXT("DslSugar")) },

			{ TEXT("inline operators and unary minus"), TEXT(
				"(event `DslUnary`\n"
				"  (`self.SetActorTickInterval` (- 7.0)))\n"), true, {}, {}, EntryScope(TEXT("DslUnary")) },

			/** Literals type an operator's wildcard operands themselves: an Int at the default width
			 *  once no other operand decides, a Float or Bool at once. No literal node is needed. */
			{ TEXT("int literals type an operator at the default width"), TEXT(
				"(event `DslLiteralInt`\n"
				"  (if (> 2 1)\n"
				"    (`KismetSystemLibrary.PrintString` \"int\")))\n"), true, {},
				[](FAutomationTestBase& Test, const FCaseResult& Result)
				{
					ExpectLiteralTypedOperator(Test, *Result.Asset, TEXT("MakeLiteralInt"), UEdGraphSchema_K2::PC_Int);
				},
				EntryScope(TEXT("DslLiteralInt")) },

			{ TEXT("float literals type an operator"), TEXT(
				"(event `DslLiteralFloat`\n"
				"  (if (> 2.0 1.0)\n"
				"    (`KismetSystemLibrary.PrintString` \"float\")))\n"), true, {},
				[](FAutomationTestBase& Test, const FCaseResult& Result)
				{
					ExpectLiteralTypedOperator(Test, *Result.Asset, TEXT("MakeLiteralDouble"), UEdGraphSchema_K2::PC_Real);
				},
				EntryScope(TEXT("DslLiteralFloat")) },

			// Setting only default values leaves a comparison untyped, so one literal arrives as a node.
			{ TEXT("default literals keep a comparison typed"), TEXT(
				"(event `DslDefaultCompare`\n"
				"  (if (> 0.0 0.0)\n"
				"    (`KismetSystemLibrary.PrintString` \"never\")))\n"), true, {},
				[](FAutomationTestBase& Test, const FCaseResult& Result)
				{
					Test.TestEqual(TEXT("one literal node"), CountCallsTo(*Result.Asset, TEXT("MakeLiteralDouble")), 1);
					UK2Node_PromotableOperator* Operator = SoleNode<UK2Node_PromotableOperator>(Test, *Result.Asset);
					const UEdGraphPin* A = Operator ? Operator->FindPin(FName(TEXT("A")), EGPD_Input) : nullptr;
					Test.TestTrue(TEXT("the comparison is typed real"), A && A->PinType.PinCategory == UEdGraphSchema_K2::PC_Real);
				},
				EntryScope(TEXT("DslDefaultCompare")) },

			{ TEXT("bool literals type an operator"), TEXT(
				"(event `DslLiteralBool`\n"
				"  (if (== true false)\n"
				"    (`KismetSystemLibrary.PrintString` \"bool\")))\n"), true, {},
				[](FAutomationTestBase& Test, const FCaseResult& Result)
				{
					ExpectLiteralTypedOperator(Test, *Result.Asset, TEXT("MakeLiteralBool"), UEdGraphSchema_K2::PC_Boolean);
				},
				EntryScope(TEXT("DslLiteralBool")) },

			// The connection resolves the wildcard type before the pending literal is applied.
			{ TEXT("a wildcard literal deferred until the other operand types the pin"), TEXT(
				"(event `DslWildcardDeferred`\n"
				"  (if (== 3 (`KismetMathLibrary.Round` 2.5))\n"
				"    (`KismetSystemLibrary.PrintString` \"three\")))\n"), true, {},
				[](FAutomationTestBase& Test, const FCaseResult& Result)
				{
					Test.TestEqual(TEXT("no literal maker was needed"), CountCallsTo(*Result.Asset, TEXT("MakeLiteralInt")), 0);
				},
				EntryScope(TEXT("DslWildcardDeferred")) },

			// Whole-number literals on an operator its output typed real read in the pin's form.
			{ TEXT("int literals on an operator typed real by its output"), TEXT(
				"(event `DslRealByOutput`\n"
				"  (`self.SetActorTickInterval` (+ 1 2)))\n"), true, {}, {}, EntryScope(TEXT("DslRealByOutput")),
				TEXT("(event `DslRealByOutput`\n"
				"  (`self.SetActorTickInterval` (+ 1.0 2.0)))\n") },

			/** An int link wires before the Float literal on the other operand, so the operator settles
			 *  on double + double with the int wired straight in. Either operand order ends the same,
			 *  with no conversion node and a real output, and reads back as written. */
			{ TEXT("a float literal ahead of an int operand"), TEXT(
				"(event `DslFloatFirst`\n"
				"  (`self.SetActorTickInterval` (+ 1.0 (`KismetMathLibrary.Round` 2.5))))\n"), true, {},
				[](FAutomationTestBase& Test, const FCaseResult& Result)
				{
					ExpectRealOperatorWithoutConversion(Test, *Result.Asset);
				},
				EntryScope(TEXT("DslFloatFirst")) },

			{ TEXT("a float literal after an int operand"), TEXT(
				"(event `DslFloatSecond`\n"
				"  (`self.SetActorTickInterval` (+ (`KismetMathLibrary.Round` 2.5) 1.0)))\n"), true, {},
				[](FAutomationTestBase& Test, const FCaseResult& Result)
				{
					ExpectRealOperatorWithoutConversion(Test, *Result.Asset);
				},
				EntryScope(TEXT("DslFloatSecond")) },

			/** A Select's type is a whole value type, arrays included. A Character array option then a
			 *  Pawn array option widen to the Pawn array both are, as the read replays unannotated. */
			{ TEXT("a select over arrays of two classes"), TEXT(
				"(event `DslSelectArrays`\n"
				"  (set `self.DslActors` (select `bool` (`KismetMathLibrary.RandomBool`) :`false` (`self.DslCharacters`) :`true` (`self.DslPawns`))))\n"),
				true, WithActorArrays, {}, EntryScope(TEXT("DslSelectArrays")) },

			/** Options narrower than the Select's type replay to their own type, so the read names the
			 *  wider one, an array spelled as the parser reads it back. */
			{ TEXT("a select of arrays annotated wider than its options"), TEXT(
				"(event `DslSelectArraysWide`\n"
				"  (set `self.DslPawns` (select `bool` (`KismetMathLibrary.RandomBool`) :`false` (`self.DslCharacters`) :`true` (`self.DslCharacters`) :!type \"Array of Pawn Object Reference\")))\n"),
				true, WithActorArrays, {}, EntryScope(TEXT("DslSelectArraysWide")) },

			{ TEXT("boolean operator sugar over real nodes"), TEXT(
				"(event `DslOps`\n"
				"  (if (and (`KismetMathLibrary.RandomBool`) (not (`KismetMathLibrary.RandomBool`)))\n"
				"    (`KismetSystemLibrary.PrintString` \"both\")))\n"), true, {}, {}, EntryScope(TEXT("DslOps")) },

			{ TEXT("boolean operator sugar over literals"), TEXT(
				"(event `DslBoolOps`\n"
				"  (if (and (or true false) (xor true false))\n"
				"    (`KismetSystemLibrary.PrintString` \"x\")))\n"), true, {}, {}, EntryScope(TEXT("DslBoolOps")) },

			// Arithmetic and boolean operator nodes add an input for each operand past two.
			{ TEXT("operators over three operands"), TEXT(
				"(event `DslNaryOps`\n"
				"  (if (and (`KismetMathLibrary.RandomBool`) (`KismetMathLibrary.RandomBool`) (`KismetMathLibrary.RandomBool`))\n"
				"    (`self.SetActorTickInterval` (* (`self.GetGameTimeSinceCreation`) 2.0 3.0))))\n"), true, {}, {},
				EntryScope(TEXT("DslNaryOps")) },

			// A comparison's tolerance is an input past its operands, named like a call's pin.
			{ TEXT("a vector comparison with its tolerance"), TEXT(
				"(event `DslTolerance`\n"
				"  (if (== (`self.K2_GetActorLocation`) (1.0 2.0 3.0) :`ErrorTolerance` 0.5)\n"
				"    (`KismetSystemLibrary.PrintString` \"near\")))\n"), true, {}, {},
				EntryScope(TEXT("DslTolerance")) },

			// null on an operator operand waits for the other operand to type the node.
			{ TEXT("null as an operator operand"), TEXT(
				"(event `DslNullCompare`\n"
				"  (if (== null (`self.GetOwner`))\n"
				"    (`KismetSystemLibrary.PrintString` \"unowned\")))\n"), true, {},
				[](FAutomationTestBase& Test, const FCaseResult& Result)
				{
					Test.TestEqual(TEXT("the object overload is picked"), CountCallsTo(*Result.Asset, TEXT("EqualEqual_ObjectObject")), 1);
				},
				EntryScope(TEXT("DslNullCompare")) },

			// Value forms.
			/** Struct defaults read and write as the shared value forms: a vector is a tuple, a
			 *  rotator and a color are struct forms with their default fields omitted. */
			{ TEXT("struct defaults spelled as value forms"), TEXT(
				"(event `DslStructValues`\n"
				"  (`self.K2_SetActorLocation` (1.0 2.0 3.0))\n"
				"  (`self.K2_SetActorRotation` (struct :`Yaw` 90.0))\n"
				"  (`KismetSystemLibrary.PrintString` \"hi\" true true (struct :`R` 1.0 :`G` 0.5 :`A` 1.0)))\n"), true, {},
				[](FAutomationTestBase& Test, const FCaseResult& Result)
				{
					for (UEdGraphNode* Node : PageNodes(*Result.Asset))
					{
						const UK2Node_CallFunction* Call = Cast<UK2Node_CallFunction>(Node);
						const UFunction* Target = Call ? Call->GetTargetFunction() : nullptr;
						if (!Target)
						{
							continue;
						}
						if (Target->GetFName() == FName(TEXT("K2_SetActorRotation")))
						{
							const UEdGraphPin* Pin = Call->FindPin(FName(TEXT("NewRotation")), EGPD_Input);
							FRotator Rotation(ForceInit);
							if (Test.TestTrue(TEXT("the rotator pin holds text K2 parses as a rotator"),
								Pin && FDefaultValueHelper::ParseRotator(Pin->DefaultValue, Rotation)))
							{
								Test.TestEqual(TEXT("the rotator value"), Rotation, FRotator(0.0, 90.0, 0.0));
							}
						}
						if (Target->GetFName() == FName(TEXT("PrintString")))
						{
							const UEdGraphPin* Pin = Call->FindPin(FName(TEXT("TextColor")), EGPD_Input);
							FLinearColor Color(ForceInit);
							if (Test.TestTrue(TEXT("the color pin holds text K2 parses as a color"),
								Pin && Color.InitFromString(Pin->DefaultValue)))
							{
								Test.TestEqual(TEXT("the color value"), Color, FLinearColor(1.0f, 0.5f, 0.0f, 1.0f));
							}
						}
					}
				},
				EntryScope(TEXT("DslStructValues")) },

			/** Terse numerals and unquoted keys canonicalize to the value forms' spelling; a
			 *  default-valued scale drops. A struct with native Make and Break spells its members in
			 *  the Break's order (a Rotator breaks into Roll, Pitch, Yaw). */
			{ TEXT("terse tuple and struct forms canonicalized"), TEXT(
				"(event `DslTerseForms`\n"
				"  (bind _returnvalue (`KismetMathLibrary.MakeTransform` (1 2.5 3) (struct :Pitch 10 :Yaw 20 :Roll 30) (1 1 1)))\n"
				"  (`self.K2_SetActorTransform` _returnvalue)\n"
				"  (`self.K2_SetActorTransform` _returnvalue))\n"), true, {}, {}, EntryScope(TEXT("DslTerseForms")), TEXT(
				"(event `DslTerseForms`\n"
				"  (bind _returnvalue (`KismetMathLibrary.MakeTransform` (1.0 2.5 3.0) (struct :`Roll` 30.0 :`Pitch` 10.0 :`Yaw` 20.0)))\n"
				"  (`self.K2_SetActorTransform` _returnvalue)\n"
				"  (`self.K2_SetActorTransform` _returnvalue))\n") },

			{ TEXT("a struct form on a vector pin canonicalized to the tuple"), TEXT(
				"(event `DslStructAsTuple`\n"
				"  (`self.K2_SetActorLocation` (struct :`X` 1 :`Y` 2.5 :`Z` 3)))\n"), true, {}, {}, EntryScope(TEXT("DslStructAsTuple")), TEXT(
				"(event `DslStructAsTuple`\n"
				"  (`self.K2_SetActorLocation` (1.0 2.5 3.0)))\n") },

			// The leading tuple arrives before the other operand gives its wildcard pin a type.
			{ TEXT("a value form on a wildcard operand waiting for the other operand"), TEXT(
				"(event `DslWildcardTuple`\n"
				"  (bind _v (`KismetMathLibrary.MakeVector` 1.0 2.0 3.0))\n"
				"  (`self.K2_SetActorLocation` (+ (4.0 5.0 6.0) _v)))\n"), true, {}, {}, EntryScope(TEXT("DslWildcardTuple")), TEXT(
				"(event `DslWildcardTuple`\n"
				"  (`self.K2_SetActorLocation` (+ (4.0 5.0 6.0) (`KismetMathLibrary.MakeVector` 1.0 2.0 3.0))))\n") },

			/** K2 refuses a default on a by-ref pin. A value form there splits the pin and fills the
			 *  members once the node's other arguments are wired, since the split shifts the pins
			 *  after it; the read collapses each split back into the same value form. */
			{ TEXT("a value form on a by-ref struct pin"), TEXT(
				"(event `DslByRef`\n"
				"  (`KismetSystemLibrary.PrintString` (`KismetStringLibrary.Conv_RotatorToString` (`KismetMathLibrary.Quat_Rotator` (`KismetMathLibrary.Quat_Slerp` (0.0 0.0 0.0 1.0) (0.0 0.0 1.0 0.0) 0.5)))))\n"), true, {},
				[](FAutomationTestBase& Test, const FCaseResult& Result)
				{
					for (UEdGraphNode* Node : PageNodes(*Result.Asset))
					{
						const UK2Node_CallFunction* Call = Cast<UK2Node_CallFunction>(Node);
						if (Call && Call->GetTargetFunction() && Call->GetTargetFunction()->GetFName() == FName(TEXT("Quat_Slerp")))
						{
							const UEdGraphPin* A = Call->FindPin(FName(TEXT("A")), EGPD_Input);
							const UEdGraphPin* B = Call->FindPin(FName(TEXT("B")), EGPD_Input);
							const UEdGraphPin* Alpha = Call->FindPin(FName(TEXT("Alpha")), EGPD_Input);
							Test.TestEqual(TEXT("both by-ref pins are split into their four members"), (A ? A->SubPins.Num() : 0) + (B ? B->SubPins.Num() : 0), 8);
							Test.TestEqual(TEXT("the argument after the splits lands on its own pin"), Alpha ? Alpha->DefaultValue : FString(), FString(TEXT("0.5")));
						}
					}
				},
				EntryScope(TEXT("DslByRef")) },

			/** The Vector2D operand selects Vector2D division. The lower-ranked Float input preserves
			 *  that overload, so the DSL reads back without an added conversion. */
			{ TEXT("a struct divided by a float through an explicit operand conversion"), TEXT(
				"(event `DslPairOverload`\n"
				"  (`KismetSystemLibrary.PrintString` (`KismetStringLibrary.Conv_Vector2dToString` (/ (`KismetMathLibrary.Conv_IntPointToVector2D` (`self.DslPoint`)) (`KismetMathLibrary.Conv_IntToDouble` 3)))))\n"), true,
				[](UBlueprint& Blueprint) { AddVariable(Blueprint, TEXT("DslPoint"), StructType(TBaseStructure<FIntPoint>::Get())); },
				[](FAutomationTestBase& Test, const FCaseResult& Result)
				{
					UK2Node_PromotableOperator* Divide = SoleNode<UK2Node_PromotableOperator>(Test, *Result.Asset);
					const UFunction* Target = Divide ? Divide->GetTargetFunction() : nullptr;
					Test.TestTrue(TEXT("the operator divides a Vector2D"),
						Target && Target->GetName().StartsWith(TEXT("Divide_Vector2D"), ESearchCase::CaseSensitive));
				},
				EntryScope(TEXT("DslPairOverload")) },

			// Setting the class retypes this call's output before the remaining positional values are applied.
			{ TEXT("literals baked through a class-dependent pin reshape"), TEXT(
				"(event `DslClassReshape`\n"
				"  (`GameplayStatics.GetAllActorsOfClassWithTag` \"/Script/Engine.Pawn\" \"DslTag\"))\n"), true, {}, {},
				EntryScope(TEXT("DslClassReshape")) },

			// Struct verbs.
			/** Set-members pins start hidden and are revealed by name. StructRef needs a Make node
			 *  because K2 rejects literal defaults and unconnected by-ref pins. */
			{ TEXT("a struct setter that reveals the member the text names"), TEXT(
				"(event `DslSetFields`\n"
				"  (setmembers `Margin` :`StructRef` (make `Margin` 1.0) :`Top` 2.0))\n"), true, {},
				[](FAutomationTestBase& Test, const FCaseResult& Result)
				{
					UK2Node_SetFieldsInStruct* Setter = SoleNode<UK2Node_SetFieldsInStruct>(Test, *Result.Asset);
					if (!Setter)
					{
						return;
					}
					TArray<FString> Shown;
					for (const FOptionalPinFromProperty& Record : Setter->ShowPinForProperties)
					{
						if (Record.bShowPin)
						{
							Shown.Add(Record.PropertyName.ToString());
						}
					}
					Test.TestEqual(TEXT("only the named member is revealed"), FString::Join(Shown, TEXT(", ")), TEXT("Top"));
					Test.TestNotNull(TEXT("the revealed member has a live pin"), Setter->FindPin(FName(TEXT("Top")), EGPD_Input));
					Test.TestNull(TEXT("an unnamed member stays pinless"), Setter->FindPin(FName(TEXT("Left")), EGPD_Input));
				},
				EntryScope(TEXT("DslSetFields")) },

			// A struct without a native break function breaks through the break verb.
			{ TEXT("a struct broken with the break verb"), TEXT(
				"(event `DslBreakStruct`\n"
				"  (bind (_min _max) (break `Box` (`KismetMathLibrary.MakeBox` (1.0 2.0 3.0) (4.0 5.0 6.0))))\n"
				"  (`self.K2_SetActorLocation` _min)\n"
				"  (`self.K2_SetActorLocation` _max))\n"), true, {},
				[](FAutomationTestBase& Test, const FCaseResult& Result)
				{
					UK2Node_BreakStruct* BreakNode = SoleNode<UK2Node_BreakStruct>(Test, *Result.Asset);
					Test.TestTrue(TEXT("the break wraps the Box struct"),
						BreakNode && BreakNode->StructType && BreakNode->StructType->GetFName() == FName(TEXT("Box")));
				},
				EntryScope(TEXT("DslBreakStruct")) },

			// Casts and class references.
			// :!pure true makes the cast pure, removing exec pins and exposing bSuccess as data.
			{ TEXT("a cast made pure so its success pin is data"), TEXT(
				"(event `DslPureCast`\n"
				"  (bind (_pawn _ok) (cast `Pawn` self :!pure true))\n"
				"  (if _ok\n"
				"    (`KismetSystemLibrary.PrintString` \"pawn\")))\n"), true, {},
				[](FAutomationTestBase& Test, const FCaseResult& Result)
				{
					UK2Node_DynamicCast* CastNode = SoleNode<UK2Node_DynamicCast>(Test, *Result.Asset);
					if (!CastNode)
					{
						return;
					}
					Test.TestTrue(TEXT("the cast is pure"), CastNode->IsNodePure());
					Test.TestEqual(TEXT("visible cast outputs"), VisiblePinNames(*CastNode, EGPD_Output), TEXT("AsPawn, bSuccess"));
					Test.TestEqual(TEXT("visible cast inputs"), VisiblePinNames(*CastNode, EGPD_Input), TEXT("Object"));
				},
				EntryScope(TEXT("DslPureCast")), TEXT(
				"(event `DslPureCast`\n"
				"  (bind (_aspawn _bsuccess) (cast `Pawn` self :!pure true))\n"
				"  (if _bsuccess\n"
				"    (`KismetSystemLibrary.PrintString` \"pawn\")))\n") },

			// Only the pure cast has a bSuccess output. The read spells a non-first output as a grouped bind.
			{ TEXT("a pure cast read only for its success flag"), TEXT(
				"(event `DslCastFlag`\n"
				"  (if (`.bSuccess` (cast `Pawn` self :!pure true))\n"
				"    (`KismetSystemLibrary.PrintString` \"pawn\")))\n"), true, {},
				[](FAutomationTestBase& Test, const FCaseResult& Result)
				{
					UK2Node_DynamicCast* CastNode = SoleNode<UK2Node_DynamicCast>(Test, *Result.Asset);
					Test.TestTrue(TEXT("the cast is pure"), CastNode && CastNode->IsNodePure());
				},
				EntryScope(TEXT("DslCastFlag")), TEXT(
				"(event `DslCastFlag`\n"
				"  (bind (_aspawn _bsuccess) (cast `Pawn` self :!pure true))\n"
				"  (if _bsuccess\n"
				"    (`KismetSystemLibrary.PrintString` \"pawn\")))\n") },

			// A pure cast already in an asset reads back with :!pure true and writes back as the same node.
			{ TEXT("a pure cast with value and success"), TEXT(
				"(event `DslCast`\n"
				"  (bind (_aspawn _bsuccess) (cast `Pawn` (`self.DslTarget`) :!pure true))\n"
				"  (if _bsuccess\n"
				"    (`KismetSystemLibrary.PrintString` \"pawn\")))\n"), true, WithTarget,
				[](FAutomationTestBase& Test, const FCaseResult& Result)
				{
					UK2Node_DynamicCast* CastNode = SoleNode<UK2Node_DynamicCast>(Test, *Result.Asset);
					Test.TestTrue(TEXT("the cast is pure"), CastNode && CastNode->IsNodePure());
				},
				EntryScope(TEXT("DslCast")) },

			{ TEXT("a class cast spelled with the castclass verb"), TEXT(
				"(event `DslClassCast`\n"
				"  (castclass `Pawn` (`GameplayStatics.GetObjectClass` self)))\n"), true, {},
				[](FAutomationTestBase& Test, const FCaseResult& Result)
				{
					UK2Node_ClassDynamicCast* CastNode = SoleNode<UK2Node_ClassDynamicCast>(Test, *Result.Asset);
					Test.TestTrue(TEXT("the class cast targets Pawn"), CastNode && CastNode->TargetType == APawn::StaticClass());
				},
				EntryScope(TEXT("DslClassCast")) },

			/** cast over an enum reference is the byte-to-enum cast; enumliteral spells an enum
			 *  value as an expression. Both feed the enum switch to prove the types line up. */
			{ TEXT("byte-to-enum cast and enum literal feeding an enum switch"), TEXT(
				"(event `DslEnumCast`\n"
				"  (switch `EEndPlayReason` (cast `EEndPlayReason` 1)\n"
				"    (:`Destroyed`\n"
				"      (`KismetSystemLibrary.PrintString` (`KismetStringLibrary.Conv_ByteToString` (enumliteral `EEndPlayReason` \"Destroyed\"))))))\n"), true, {},
				[](FAutomationTestBase& Test, const FCaseResult& Result)
				{
					UK2Node_CastByteToEnum* CastNode = SoleNode<UK2Node_CastByteToEnum>(Test, *Result.Asset);
					if (!CastNode)
					{
						return;
					}
					Test.TestEqual(TEXT("the cast carries the enum"), GetNameSafe(CastNode->Enum), FString(TEXT("EEndPlayReason")));
					Test.TestTrue(TEXT("the cast is the safe variant"), CastNode->bSafe);
					const UK2Node* LiteralNode = SoleNode<UK2Node_EnumLiteral>(Test, *Result.Asset);
					const UEdGraphPin* ValuePin = LiteralNode ? LiteralNode->FindPin(FName(TEXT("Enum")), EGPD_Input) : nullptr;
					if (Test.TestNotNull(TEXT("the literal's value pin exists"), ValuePin))
					{
						check(ValuePin);
						Test.TestEqual(TEXT("the literal holds the enumerator"), ValuePin->DefaultValue, FString(TEXT("Destroyed")));
					}
				},
				EntryScope(TEXT("DslEnumCast")) },

			// A byte-to-enum cast is always pure, so :!pure true is redundant and read drops it.
			{ TEXT("a byte-to-enum cast accepts a redundant :!pure true"), TEXT(
				"(event `DslEnumCast`\n"
				"  (`KismetSystemLibrary.PrintString` (`KismetStringLibrary.Conv_ByteToString` (cast `EEndPlayReason` 1 :!pure true))))\n"), true, {}, {},
				EntryScope(TEXT("DslEnumCast")), TEXT(
				"(event `DslEnumCast`\n"
				"  (`KismetSystemLibrary.PrintString` (`KismetStringLibrary.Conv_ByteToString` (cast `EEndPlayReason` 1))))\n") },

			/** Class defaults read through the defaults verb; the head names the class, the Class
			 *  pin stays argument-free, and a selector reveals the output it names. */
			{ TEXT("class defaults read through the defaults verb"), TEXT(
				"(event `DslDefaults`\n"
				"  (`KismetSystemLibrary.PrintString` (`KismetStringLibrary.Conv_BoolToString` (`.bHidden` (defaults `Actor`)))))\n"), true, {},
				[](FAutomationTestBase& Test, const FCaseResult& Result)
				{
					UK2Node_GetClassDefaults* DefaultsNode = SoleNode<UK2Node_GetClassDefaults>(Test, *Result.Asset);
					if (!DefaultsNode)
					{
						return;
					}
					const UEdGraphPin* ClassPin = DefaultsNode->FindPin(FName(TEXT("Class")), EGPD_Input);
					Test.TestTrue(TEXT("the head class landed on the pin"), ClassPin && ClassPin->DefaultObject == AActor::StaticClass());
					Test.TestNotNull(TEXT("the named property has a live output pin"), DefaultsNode->FindPin(FName(TEXT("bHidden")), EGPD_Output));
				},
				EntryScope(TEXT("DslDefaults")) },

			// A wired class pin rides as the defaults verb's single argument; the head keeps the type.
			{ TEXT("class defaults with a wired class pin"), TEXT(
				"(event `DslWiredDefaults`\n"
				"  (`KismetSystemLibrary.PrintString` (`KismetStringLibrary.Conv_BoolToString` (`.bUseControllerRotationPitch` (defaults `Pawn` (castclass `Pawn` (`GameplayStatics.GetObjectClass` self)))))))\n"), true, {},
				[](FAutomationTestBase& Test, const FCaseResult& Result)
				{
					UK2Node_GetClassDefaults* DefaultsNode = SoleNode<UK2Node_GetClassDefaults>(Test, *Result.Asset);
					const UEdGraphPin* ClassPin = DefaultsNode ? DefaultsNode->FindPin(FName(TEXT("Class")), EGPD_Input) : nullptr;
					Test.TestTrue(TEXT("the class pin is wired"), ClassPin && ClassPin->LinkedTo.Num() == 1);
				},
				// The class-pin source is hoisted even though only the defaults node reads it.
				EntryScope(TEXT("DslWiredDefaults")), TEXT(
				"(event `DslWiredDefaults`\n"
				"  (bind _aspawn (castclass `Pawn` (`GameplayStatics.GetObjectClass` self)))\n"
				"  (`KismetSystemLibrary.PrintString` (`KismetStringLibrary.Conv_BoolToString` (`.bUseControllerRotationPitch` (defaults `Pawn` _aspawn)))))\n") },

			// A subsystem getter spells its class reference; no action registry is consulted.
			{ TEXT("a subsystem read through its class reference"), TEXT(
				"(event `DslSubsystem`\n"
				"  (`KismetSystemLibrary.PrintString` (`KismetSystemLibrary.GetDisplayName` (subsystem `LevelInstanceSubsystem`))))\n"), true, {},
				[](FAutomationTestBase& Test, const FCaseResult& Result)
				{
					UK2Node_GetSubsystem* Getter = SoleNode<UK2Node_GetSubsystem>(Test, *Result.Asset);
					const UEdGraphPin* ResultPin = Getter ? Getter->GetResultPin() : nullptr;
					const UObject* Class = ResultPin ? ResultPin->PinType.PinSubCategoryObject.Get() : nullptr;
					Test.TestTrue(TEXT("the getter's result is typed by the named subsystem class"), Class && Class->GetName() == TEXT("LevelInstanceSubsystem"));
				},
				EntryScope(TEXT("DslSubsystem")) },

			// Selects.
			/** A Select's head types its Index pin before anything wires; a bool index names its
			 *  options false and true, in pin order. */
			{ TEXT("a bool select over the real option and index pins"), TEXT(
				"(event `DslSelect`\n"
				"  (`KismetSystemLibrary.PrintString` (select `bool` (`KismetMathLibrary.RandomBool`) :`false` \"no\" :`true` \"yes\")))\n"), true, {},
				[](FAutomationTestBase& Test, const FCaseResult& Result)
				{
					UK2Node_Select* SelectNode = SoleNode<UK2Node_Select>(Test, *Result.Asset);
					if (!SelectNode)
					{
						return;
					}
					Test.TestEqual(TEXT("real select inputs"), VisiblePinNames(*SelectNode, EGPD_Input), TEXT("Option 0, Option 1, Index"));
					const UEdGraphPin* IndexPin = SelectNode->FindPin(FName(TEXT("Index")), EGPD_Input);
					Test.TestTrue(TEXT("the head types the index pin"), IndexPin && IndexPin->PinType.PinCategory == UEdGraphSchema_K2::PC_Boolean);
					// Agreeing literal options type the node, as they type a Make container.
					const UEdGraphPin* FirstOption = SelectNode->FindPin(FName(TEXT("Option 0")), EGPD_Input);
					Test.TestTrue(TEXT("the literals type the option pins"), FirstOption && FirstOption->PinType.PinCategory == UEdGraphSchema_K2::PC_String);
				},
				EntryScope(TEXT("DslSelect")) },

			/** A fresh Select carries two options; an int head grows the node to the highest case
			 *  named. The engine refuses to grow a bool-indexed Select, so the index is an int. */
			{ TEXT("a select grown to a third option"), TEXT(
				"(event `DslSelectGrows`\n"
				"  (`KismetSystemLibrary.PrintString` (select `int` (`self.DslChoice`) :`0` \"a\" :`1` \"b\" :`2` \"c\")))\n"), true,
				[](UBlueprint& Blueprint) { AddChoiceVariable(Blueprint); },
				[](FAutomationTestBase& Test, const FCaseResult& Result)
				{
					UK2Node_Select* SelectNode = SoleNode<UK2Node_Select>(Test, *Result.Asset);
					if (!SelectNode)
					{
						return;
					}
					Test.TestEqual(TEXT("the grown select's inputs"), VisiblePinNames(*SelectNode, EGPD_Input), TEXT("Option 0, Option 1, Option 2, Index"));
					const UEdGraphPin* IndexPin = SelectNode->FindPin(FName(TEXT("Index")), EGPD_Input);
					Test.TestTrue(TEXT("the head types the index pin"), IndexPin && IndexPin->PinType.PinCategory == UEdGraphSchema_K2::PC_Int);
				},
				EntryScope(TEXT("DslSelectGrows")) },

			// Cases print in pin order, so a document that lists true first reads back false first.
			{ TEXT("select cases canonicalized to pin order"), TEXT(
				"(event `DslSelectKeyword`\n"
				"  (`KismetSystemLibrary.PrintString` (select `bool` (`KismetMathLibrary.RandomBool`) :`true` \"x\" :`false` \"y\")))\n"), true, {}, {},
				EntryScope(TEXT("DslSelectKeyword")), TEXT(
				"(event `DslSelectKeyword`\n"
				"  (`KismetSystemLibrary.PrintString` (select `bool` (`KismetMathLibrary.RandomBool`) :`false` \"y\" :`true` \"x\")))\n") },

			// An enum index names its options by entry; the head spells the enum's reference.
			{ TEXT("an enum-indexed select with entry-named cases"), TEXT(
				"(event `DslSelectEnum`\n"
				"  (`KismetSystemLibrary.PrintString` (select `EEndPlayReason` (`self.DslReason`) :`Destroyed` \"d\" :`Quit` \"q\")))\n"), true,
				[](UBlueprint& Blueprint) { AddReasonVariable(Blueprint); },
				[](FAutomationTestBase& Test, const FCaseResult& Result)
				{
					UK2Node_Select* SelectNode = SoleNode<UK2Node_Select>(Test, *Result.Asset);
					Test.TestEqual(TEXT("entry-named options"), SelectNode ? VisiblePinNames(*SelectNode, EGPD_Input) : FString(),
						TEXT("Destroyed, LevelTransition, EndPlayInEditor, RemovedFromWorld, Quit, Index"));
				},
				EntryScope(TEXT("DslSelectEnum")) },

			/** K2 accepts an enum wire into a byte index. The head keeps the node byte-indexed with
			 *  numbered options, where a wire into a fresh wildcard index would adopt the enum. */
			{ TEXT("a byte-indexed select fed by an enum variable"), TEXT(
				"(event `DslSelectByte`\n"
				"  (`KismetSystemLibrary.PrintString` (select `byte` (`self.DslReason`) :`0` \"a\" :`1` \"b\" :`2` \"c\")))\n"), true,
				[](UBlueprint& Blueprint) { AddReasonVariable(Blueprint); },
				[](FAutomationTestBase& Test, const FCaseResult& Result)
				{
					UK2Node_Select* SelectNode = SoleNode<UK2Node_Select>(Test, *Result.Asset);
					const UEdGraphPin* IndexPin = SelectNode ? SelectNode->FindPin(FName(TEXT("Index")), EGPD_Input) : nullptr;
					Test.TestTrue(TEXT("a byte index with no enum"),
						IndexPin && IndexPin->PinType.PinCategory == UEdGraphSchema_K2::PC_Byte && !IndexPin->PinType.PinSubCategoryObject.IsValid());
					Test.TestEqual(TEXT("numbered options"), SelectNode ? VisiblePinNames(*SelectNode, EGPD_Input) : FString(), TEXT("Option 0, Option 1, Option 2, Index"));
				},
				EntryScope(TEXT("DslSelectByte")) },

			/** Literal-only options type nothing, so the Select names its value type with :!type,
			 *  the annotation a literal-only Make container takes; the enum literals then import.
			 *  "Destroyed" is the enum's first entry, the typed pin's own default, so it reads back
			 *  unwritten like any option at default. */
			{ TEXT("a select over enum literals typed by :!type"), TEXT(
				"(event `DslSelectEnumLiterals`\n"
				"  (set `self.DslReason` (select `bool` (`KismetMathLibrary.RandomBool`) :`false` \"Destroyed\" :`true` \"Quit\" :!type \"EEndPlayReason Enum\")))\n"), true,
				[](UBlueprint& Blueprint) { AddReasonVariable(Blueprint); }, {},
				EntryScope(TEXT("DslSelectEnumLiterals")), TEXT(
				"(event `DslSelectEnumLiterals`\n"
				"  (set `self.DslReason` (select `bool` (`KismetMathLibrary.RandomBool`) :`true` \"Quit\" :!type \"EEndPlayReason Enum\")))\n") },

			{ TEXT("a select over text literals typed by :!type"), TEXT(
				"(event `DslSelectText`\n"
				"  (`KismetSystemLibrary.PrintText` (select `bool` (`KismetMathLibrary.RandomBool`) :`false` \"no\" :`true` \"yes\" :!type \"Text\")))\n"), true, {},
				[](FAutomationTestBase& Test, const FCaseResult& Result)
				{
					const UK2Node_Select* SelectNode = SoleNode<UK2Node_Select>(Test, *Result.Asset);
					int32 Localizable = 0;
					for (const UEdGraphPin* Pin : SelectNode ? SelectNode->Pins : TArray<UEdGraphPin*>())
					{
						Localizable += Pin->PinType.PinCategory == UEdGraphSchema_K2::PC_Text && !Pin->DefaultTextValue.IsCultureInvariant()
							&& !FTextInspector::GetKey(Pin->DefaultTextValue).Get(FString()).IsEmpty();
					}
					Test.TestEqual(TEXT("both text literals are localizable"), Localizable, 2);
				},
				EntryScope(TEXT("DslSelectText")) },
			{ TEXT("a select over class paths typed by :!type"), TEXT(
				"(event `DslSelectClass`\n"
				"  (`KismetSystemLibrary.PrintString` (`KismetSystemLibrary.GetClassDisplayName` (select `bool` (`KismetMathLibrary.RandomBool`) :`false` \"/Script/Engine.Pawn\" :`true` \"/Script/Engine.Character\" :!type \"Object Class Reference\"))))\n"), true, {}, {},
				EntryScope(TEXT("DslSelectClass")) },
			{ TEXT("a select over vector values typed by :!type"), TEXT(
				"(event `DslSelectVector`\n"
				"  (if (> (`KismetMathLibrary.VSize` (select `bool` (`KismetMathLibrary.RandomBool`) :`false` (1.0 2.0 3.0) :`true` (4.0 5.0 6.0) :!type \"Vector Structure\")) 1.0)\n"
				"    (`KismetSystemLibrary.PrintString` \"far\")))\n"), true, {}, {},
				EntryScope(TEXT("DslSelectVector")) },

			// Resolve the sibling options to their shared base before the first wire fixes the type.
			{ TEXT("a three-option select over sibling classes"), TEXT(
				"(event `DslSelectThree`\n"
				"  (`KismetSystemLibrary.PrintString` (`KismetSystemLibrary.GetDisplayName` (select `int` 0 :`0` (`self.GetInstigator`) :`1` (`self.GetOwner`) :`2` (`self.GetParentActor`)))))\n"), true, {},
				[](FAutomationTestBase& Test, const FCaseResult& Result)
				{
					const UK2Node_Select* Select = SoleNode<UK2Node_Select>(Test, *Result.Asset);
					const UClass* Resolved = Select ? Cast<UClass>(Select->GetReturnValuePin()->PinType.PinSubCategoryObject.Get()) : nullptr;
					Test.TestTrue(TEXT("the select resolved to the options' shared base"), Resolved && Resolved->GetName() == TEXT("Actor"));
				},
				EntryScope(TEXT("DslSelectThree")) },

			// Containers.
			/** The write widens sibling operands to their shared base itself, so both fit the
			 *  parent-typed array and an authored :!type naming that base canonicalizes away. */
			{ TEXT("a make array whose element type is a parent of its first operand"), TEXT(
				"(event `DslMakeArray`\n"
				"  (set `self.DslComps` (`|MakeArray` (`self.DslChildComp`) (`self.DslParentComp`) :!type \"StaticMeshComponent Object Reference\")))\n"), true,
				[](UBlueprint& Blueprint)
				{
					AddObjectVariable(Blueprint, TEXT("DslComps"), UStaticMeshComponent::StaticClass(), /*bAsArray*/ true);
					AddObjectVariable(Blueprint, TEXT("DslParentComp"), UStaticMeshComponent::StaticClass(), /*bAsArray*/ false);
					AddObjectVariable(Blueprint, TEXT("DslChildComp"), UInstancedStaticMeshComponent::StaticClass(), /*bAsArray*/ false);
				},
				[](FAutomationTestBase& Test, const FCaseResult& Result)
				{
					UK2Node_MakeArray* MakeArray = SoleNode<UK2Node_MakeArray>(Test, *Result.Asset);
					if (!MakeArray)
					{
						return;
					}
					for (const TCHAR* Element : { TEXT("[0]"), TEXT("[1]") })
					{
						const UEdGraphPin* Pin = MakeArray->FindPin(FName(Element), EGPD_Input);
						if (!Test.TestNotNull(FString::Printf(TEXT("element pin %s"), Element), Pin))
						{
							continue;
						}
						Test.TestTrue(FString::Printf(TEXT("element pin %s holds the annotated type"), Element),
							Pin->PinType.PinSubCategoryObject.Get() == UStaticMeshComponent::StaticClass());
						Test.TestEqual(FString::Printf(TEXT("element pin %s kept its operand"), Element), Pin->LinkedTo.Num(), 1);
					}
				},
				EntryScope(TEXT("DslMakeArray")), TEXT(
				"(event `DslMakeArray`\n"
				"  (set `self.DslComps` (`|MakeArray` (`self.DslChildComp`) (`self.DslParentComp`))))\n") },

			// The same for a map's value half, which :!valuetype names.
			{ TEXT("a make map whose value type is a parent of its first value"), TEXT(
				"(event `DslMakeMap`\n"
				"  (set `self.DslCompMap` (`|MakeMap` \"a\" (`self.DslChildComp`) \"b\" (`self.DslParentComp`) :!valuetype \"StaticMeshComponent Object Reference\")))\n"), true,
				[](UBlueprint& Blueprint)
				{
					FEdGraphPinType MapType = StringType();
					MapType.ContainerType = EPinContainerType::Map;
					MapType.PinValueType.TerminalCategory = UEdGraphSchema_K2::PC_Object;
					MapType.PinValueType.TerminalSubCategoryObject = UStaticMeshComponent::StaticClass();
					AddVariable(Blueprint, TEXT("DslCompMap"), MapType);
					AddObjectVariable(Blueprint, TEXT("DslParentComp"), UStaticMeshComponent::StaticClass(), /*bAsArray*/ false);
					AddObjectVariable(Blueprint, TEXT("DslChildComp"), UInstancedStaticMeshComponent::StaticClass(), /*bAsArray*/ false);
				},
				[](FAutomationTestBase& Test, const FCaseResult& Result)
				{
					UK2Node_MakeMap* MakeMap = SoleNode<UK2Node_MakeMap>(Test, *Result.Asset);
					for (const TCHAR* Value : { TEXT("Value 0"), TEXT("Value 1") })
					{
						const UEdGraphPin* Pin = MakeMap ? MakeMap->FindPin(FName(Value), EGPD_Input) : nullptr;
						Test.TestTrue(FString::Printf(TEXT("%s holds the annotated type and kept its operand"), Value),
							Pin && Pin->PinType.PinSubCategoryObject.Get() == UStaticMeshComponent::StaticClass() && Pin->LinkedTo.Num() == 1);
					}
				},
				EntryScope(TEXT("DslMakeMap")), TEXT(
				"(event `DslMakeMap`\n"
				"  (set `self.DslCompMap` (`|MakeMap` \"a\" (`self.DslChildComp`) \"b\" (`self.DslParentComp`))))\n") },

			// A third operand grows the array node past its two default pins.
			{ TEXT("a make array grown for surplus positional operands"), TEXT(
				"(event `DslArrayGrowth`\n"
				"  (`KismetSystemLibrary.PrintString` (`KismetStringLibrary.Conv_IntToString` (`KismetArrayLibrary.Array_Length` (`|MakeArray` (`self.GetOwner`) (`self.GetOwner`) (`self.GetOwner`))))))\n"), true, {},
				[](FAutomationTestBase& Test, const FCaseResult& Result)
				{
					UK2Node_MakeArray* MakeArray = SoleNode<UK2Node_MakeArray>(Test, *Result.Asset);
					Test.TestTrue(TEXT("the third element pin exists and is wired"),
						MakeArray && MakeArray->FindPin(FName(TEXT("[2]")), EGPD_Input) && MakeArray->FindPin(FName(TEXT("[2]")), EGPD_Input)->LinkedTo.Num() == 1);
				},
				EntryScope(TEXT("DslArrayGrowth")) },

			/** A literal-only container has no operand to take its type from. Its literals spell it
			 *  (a quoted literal is a String); only a type no literal spells needs :!type. */
			{ TEXT("a literal-only make array typed by its literals"), TEXT(
				"(event `DslLiteralArray`\n"
				"  (`KismetSystemLibrary.PrintString` (`KismetStringLibrary.Conv_IntToString` (`KismetArrayLibrary.Array_Length` (`|MakeArray` \"k\" :!type \"String\")))))\n"), true, {}, {},
				EntryScope(TEXT("DslLiteralArray")), TEXT(
				"(event `DslLiteralArray`\n"
				"  (`KismetSystemLibrary.PrintString` (`KismetStringLibrary.Conv_IntToString` (`KismetArrayLibrary.Array_Length` (`|MakeArray` \"k\")))))\n") },

			{ TEXT("a literal-only make array of a type no literal spells"), TEXT(
				"(event `DslNameArray`\n"
				"  (`KismetSystemLibrary.PrintString` (`KismetStringLibrary.Conv_IntToString` (`KismetArrayLibrary.Array_Length` (`|MakeArray` \"k\" :!type \"Name\")))))\n"), true, {}, {},
				EntryScope(TEXT("DslNameArray")) },

			/** A Transform spells MakeTransform's parameters, so the members it omits are the ones at
			 *  the identity's values. */
			{ TEXT("a value form on a Transform pin"), TEXT(
				"(event `DslTransform`\n"
				"  (`self.K2_SetActorTransform` (struct :`Location` (1.0 2.0 3.0))))\n"), true, {}, {},
				EntryScope(TEXT("DslTransform")) },

			/** A native by-ref struct pin (UPARAM(ref)) refuses a default, so a value form lands on its
			 *  split members. A vector's members are its components in order. */
			{ TEXT("a tuple on a by-ref Vector pin"), TEXT(
				"(event `DslByRefVector`\n"
				"  (`KismetMathLibrary.Vector_Normalize` (1.0 2.0 3.0)))\n"), true, {},
				[](FAutomationTestBase& Test, const FCaseResult& Result)
				{
					UK2Node_CallFunction* Call = SoleNode<UK2Node_CallFunction>(Test, *Result.Asset);
					UEdGraphPin* Pin = Call ? Call->FindPin(FName(TEXT("A")), EGPD_Input) : nullptr;
					Test.TestTrue(TEXT("the by-ref pin is split"), Pin && Pin->PinType.bIsReference && Pin->SubPins.Num() == 3);
				},
				EntryScope(TEXT("DslByRefVector")) },

			// K2 refuses an unwired by-ref pin, so a split one at its defaults still reads as a value.
			{ TEXT("a by-ref Rotator pin at its defaults"), TEXT(
				"(event `DslByRefRotator`\n"
				"  (`BlueprintSpringMathLibrary.TrackVelocityRotator` (struct) (1.0 2.0 3.0) (struct :`Yaw` 90.0) 0.5))\n"), true, {}, {},
				EntryScope(TEXT("DslByRefRotator")) },

			/** A Transform's split members are MakeTransform's parameters, and the struct form spells
			 *  those same names. The target transform's empty default has no spelling, so the call
			 *  reads back in keyword form, which leaves out pins at their declared defaults as the
			 *  positional form does. */
			{ TEXT("a value form on a by-ref Transform pin"), TEXT(
				"(event `DslByRefTransform`\n"
				"  (`BlueprintSpringMathLibrary.CriticalSpringDampTransform` :`InOutTransform` (struct :`Location` (1.0 2.0 3.0))"
				" :`InOutVelocity` (struct :`LinearVelocity` (1.0 0.0 0.0)) :`DeltaTime` 0.1))\n"), true, {},
				[](FAutomationTestBase& Test, const FCaseResult& Result)
				{
					UK2Node_CallFunction* Call = SoleNode<UK2Node_CallFunction>(Test, *Result.Asset);
					UEdGraphPin* Pin = Call ? Call->FindPin(FName(TEXT("InOutTransform")), EGPD_Input) : nullptr;
					Test.TestTrue(TEXT("the by-ref pin is split by Make parameter names"),
						Pin && Pin->PinType.bIsReference && Call->FindPin(FName(TEXT("InOutTransform_Location")), EGPD_Input) != nullptr);
				},
				EntryScope(TEXT("DslByRefTransform")) },

			// Variables.
			{ TEXT("a member variable written with set and read back through its reference"), TEXT(
				"(event `DslVarWrite`\n"
				"  (set `self.DslScore` (+ (`self.DslScore`) 1.5)))\n"), true,
				[](UBlueprint& Blueprint) { AddVariable(Blueprint, TEXT("DslScore"), FloatType()); },
				[](FAutomationTestBase& Test, const FCaseResult& Result)
				{
					UK2Node_VariableSet* Set = SoleNode<UK2Node_VariableSet>(Test, *Result.Asset);
					Test.TestTrue(TEXT("the write targets the own variable"),
						Set && Set->VariableReference.IsSelfContext() && Set->VariableReference.GetMemberName() == FName(TEXT("DslScore")));
				},
				EntryScope(TEXT("DslVarWrite")) },

			// Returns.
			// An empty Transform default has no literal to emit; dropping it would shift the int.
			{ TEXT("a return slot held with '_' where a struct default has no spelling"), TEXT(
				"(fn `DslShape`\n"
				"  (return true _ 3))\n"), true, WithStructReturns, {}, TEXT("DslShape") },

			// A write leaves the return pins it was not given at their defaults.
			{ TEXT("a trailing unspellable return dropped instead of padded"), TEXT(
				"(fn `DslShape`\n"
				"  (return true))\n"), true, WithTrailingStructReturn, {}, TEXT("DslShape") },

			// Reads across entries and arms.
			{ TEXT("a cross-entry parameter read"), TEXT(
				"(event `DslOnStop`\n"
				"  (params (Hit :type \"Vector Structure\"))\n"
				"  (`self.K2_SetActorLocation` Hit))\n"
				"\n"
				"(event `DslBoo`\n"
				"  (`self.K2_SetActorLocation` (stale `DslOnStop` Hit)))\n"), true, WithStopEvent, {}, GraphScope() },

			{ TEXT("a stale reference in condition position"), TEXT(
				"(event `DslOnStop`\n"
				"  (params (Ready :type Boolean))\n"
				"  (`KismetSystemLibrary.PrintString` \"stop\"))\n"
				"\n"
				"(event `DslBoo`\n"
				"  (if (stale `DslOnStop` Ready)\n"
				"    (`KismetSystemLibrary.PrintString` \"go\")))\n"), true, WithReadyEvent, {}, GraphScope() },

			{ TEXT("a cross-entry statement read with the producer's bind name"), TEXT(
				"(event `DslProducer`\n"
				"  (bind _origin (`self.DslBounds`)))\n"
				"\n"
				"(event `DslReader`\n"
				"  (`self.K2_SetActorLocation` (stale `DslProducer` _origin)))\n"), true, WholeGraphWithBounds, {}, GraphScope() },

			{ TEXT("an entry-local forward read across sibling arms"), TEXT(
				"(event `DslForward`\n"
				"  (if true\n"
				"    (`self.K2_SetActorLocation` (stale _origin))\n"
				"    (else\n"
				"      (bind _origin (`self.DslBounds`)))))\n"), true, WithBounds, {}, EntryScope(TEXT("DslForward")) },
		};

		RoundTrip.RefusedCases = {
			// Cast purity is stated with :!pure, never inferred from a bind or a selector.
			{ TEXT("a two-name bind on an exec cast"), TEXT(
				"(event `DslBad`\n"
				"  (bind (_pawn _ok) (cast `Pawn` (`self.DslTarget`))))\n"), BlueprintDsl::ErrorCodes::CastPurityMismatch, TEXT("add :!pure true"), WithTarget, EntryScope(TEXT("DslBad")) },
			{ TEXT("the success output selected on an exec cast"), TEXT(
				"(event `DslBad`\n"
				"  (if (`.bSuccess` (cast `Pawn` (`self.DslTarget`)))\n"
				"    (`KismetSystemLibrary.PrintString` \"pawn\")))\n"), BlueprintDsl::ErrorCodes::CastPurityMismatch, TEXT("no success output"), WithTarget, EntryScope(TEXT("DslBad")) },
			{ TEXT("a mistyped output selected on an exec cast"), TEXT(
				"(event `DslBad`\n"
				"  (if (`.bSuccesss` (cast `Pawn` (`self.DslTarget`)))\n"
				"    (`KismetSystemLibrary.PrintString` \"pawn\")))\n"), BlueprintDsl::ErrorCodes::UnsupportedComponent, TEXT("\".bSuccesss\""), WithTarget, EntryScope(TEXT("DslBad")) },
			{ TEXT(":!pure on a call with no pure form"), TEXT(
				"(event `DslBad`\n"
				"  (`KismetSystemLibrary.PrintString` \"x\" :!pure true))\n"), BlueprintDsl::ErrorCodes::PureMetaNotApplicable, TEXT("only an object or class cast takes :!pure"), {}, EntryScope(TEXT("DslBad")) },
			{ TEXT(":!pure false on a byte-to-enum cast"), TEXT(
				"(event `DslBad`\n"
				"  (`KismetSystemLibrary.PrintString` (`KismetStringLibrary.Conv_ByteToString` (cast `EEndPlayReason` 1 :!pure false))))\n"), BlueprintDsl::ErrorCodes::PureMetaNotApplicable, TEXT("always pure"), {}, EntryScope(TEXT("DslBad")) },
			{ TEXT(":!pure on operator shorthand"), TEXT(
				"(event `DslBad`\n"
				"  (`self.SetActorTickInterval` (+ 1.0 2.0 :!pure true)))\n"), BlueprintDsl::ErrorCodes::MalformedMeta, TEXT(":!pure"), {}, EntryScope(TEXT("DslBad")) },
			// Wildcard terminal metadata: :!type on containers and selects; :!valuetype only on maps.
			{ TEXT(":!type on a call with no wildcard terminal"), TEXT(
				"(event `DslBadTypeMeta`\n"
				"  (`KismetSystemLibrary.PrintString` \"x\" :!type \"String\"))\n"), BlueprintDsl::ErrorCodes::TypeMetaNotApplicable, TEXT("cannot carry"), {}, EntryScope(TEXT("DslBadTypeMeta")) },
			{ TEXT(":!valuetype on an array"), TEXT(
				"(event `DslBadValueType`\n"
				"  (`KismetSystemLibrary.PrintString` (`KismetStringLibrary.Conv_IntToString` (`KismetArrayLibrary.Array_Length` (`|MakeArray` 1 2 :!valuetype \"Integer\")))))\n"),
				BlueprintDsl::ErrorCodes::TypeMetaNotApplicable, TEXT("applies only to Make Map"), {}, EntryScope(TEXT("DslBadValueType")) },
			{ TEXT(":!type naming no type"), TEXT(
				"(event `DslBadTypeName`\n"
				"  (`KismetSystemLibrary.PrintString` (`KismetStringLibrary.Conv_IntToString` (`KismetArrayLibrary.Array_Length` (`|MakeArray` 1 2 :!type \"NoSuchType Object Reference\")))))\n"),
				BlueprintDsl::ErrorCodes::TypeMetaNotApplicable, TEXT("names no pin type"), {}, EntryScope(TEXT("DslBadTypeName")) },
			{ TEXT(":!valuetype on a select"), TEXT(
				"(event `DslBadSelectMeta`\n"
				"  (`KismetSystemLibrary.PrintString` (select `bool` true :`false` \"a\" :`true` \"b\" :!valuetype \"String\")))\n"),
				BlueprintDsl::ErrorCodes::TypeMetaNotApplicable, TEXT(":!valuetype"), {}, EntryScope(TEXT("DslBadSelectMeta")) },

			// Output selection.
			// :!type steers node creation, and a selector creates nothing for it to steer.
			{ TEXT("semantic metadata on an output selector"), TEXT(
				"(event `DslBad`\n"
				"  (`KismetSystemLibrary.PrintString` (`.ReturnValue` (`KismetMathLibrary.FMod` 5.0 2.0) :!type \"Actor Object Reference\")))\n"),
				BlueprintDsl::ErrorCodes::MalformedComponent, TEXT(":!pos"), {}, EntryScope(TEXT("DslBad")) },

			{ TEXT("an unknown pin selection"), TEXT(
				"(event `DslBad`\n"
				"  (`KismetSystemLibrary.PrintString` (`.Nope` (`KismetMathLibrary.FMod` 5.0 2.0))))\n"),
				BlueprintDsl::ErrorCodes::UnsupportedComponent, TEXT("\".Nope\""), {}, EntryScope(TEXT("DslBad")) },

			// A non-component attribute dispatches to the pin-select path, whose operand must name a producer.
			{ TEXT("a pin selection over a literal"), TEXT(
				"(event `DslBad`\n"
				"  (`KismetSystemLibrary.PrintString` (`.Foo` 5)))\n"), BlueprintDsl::ErrorCodes::MalformedComponent, TEXT("call or a bound name"), {}, EntryScope(TEXT("DslBad")) },

			// Binds.
			// MakeVector has one output and no pure form, so the retry must not paper over it.
			{ TEXT("a two-name bind over a one-output call"), TEXT(
				"(event `DslBad`\n"
				"  (bind (_a _b) (`KismetMathLibrary.MakeVector` 1.0 2.0 3.0)))\n"), BlueprintDsl::ErrorCodes::MultiBindCountMismatch, FString(), {}, EntryScope(TEXT("DslBad")) },

			{ TEXT("a bind target naming a member the node lacks"), TEXT(
				"(event `DslBad`\n"
				"  (bind ((`Nope` _x)) (defaults `Actor`)))\n"), BlueprintDsl::ErrorCodes::UnknownPin, TEXT("Nope"), {}, EntryScope(TEXT("DslBad")) },

			{ TEXT("a bind target mixing named and positional slots"), TEXT(
				"(event `DslBad`\n"
				"  (bind ((`bHidden` _hidden) _other) (defaults `Actor`)))\n"), BlueprintDsl::ErrorCodes::InvalidBindName, FString(), {}, EntryScope(TEXT("DslBad")) },

			{ TEXT("a bind without a value"), TEXT(
				"(event `DslBad`\n"
				"  (bind))\n"), BlueprintDsl::ErrorCodes::MalformedBind, FString(), {}, EntryScope(TEXT("DslBad")) },

			{ TEXT("a literal bind target"), TEXT(
				"(event `DslBad`\n"
				"  (bind 7 (`KismetMathLibrary.MakeVector` 1.0 2.0 3.0)))\n"), BlueprintDsl::ErrorCodes::InvalidBindName, TEXT("got: 7"), {}, EntryScope(TEXT("DslBad")) },

			// Bindings are immutable aliases.
			{ TEXT("rebinding a plain name"), TEXT(
				"(event `DslBad`\n"
				"  (bind x (`KismetSystemLibrary.MakeLiteralString` \"a\"))\n"
				"  (bind x (`KismetSystemLibrary.MakeLiteralString` \"b\")))\n"), BlueprintDsl::ErrorCodes::DuplicateBindName, TEXT("cannot rebind 'x'"), {}, EntryScope(TEXT("DslBad")) },

			{ TEXT("rebinding a name inside a tuple"), TEXT(
				"(event `DslBad`\n"
				"  (bind (a b) (`self.GetActorBounds` true))\n"
				"  (bind (b c) (`self.GetActorBounds` true)))\n"), BlueprintDsl::ErrorCodes::DuplicateBindName, TEXT("already-bound name(s)"), {}, EntryScope(TEXT("DslBad")) },

			// Value forms and literals.
			{ TEXT("a tuple on a string pin"), TEXT(
				"(event `DslBad`\n"
				"  (`KismetSystemLibrary.PrintString` (1 2 3)))\n"), BlueprintDsl::ErrorCodes::PinValueRejected, FString(), {}, EntryScope(TEXT("DslBad")) },

			{ TEXT("a value form as a bind value"), TEXT(
				"(event `DslBad`\n"
				"  (bind v (1 2 3))\n"
				"  (`self.K2_SetActorLocation` v))\n"), BlueprintDsl::ErrorCodes::ValueFormMisplaced, FString(), {}, EntryScope(TEXT("DslBad")) },

			{ TEXT("a value form on a wildcard pin"), TEXT(
				"(event `DslBad`\n"
				"  (`KismetSystemLibrary.PrintString` (`KismetStringLibrary.Conv_IntToString` (`KismetArrayLibrary.Array_Length` (`|MakeArray` (1 2 3))))))\n"),
				BlueprintDsl::ErrorCodes::WildcardPinValue, TEXT("Wildcard"), {}, EntryScope(TEXT("DslBad")) },

			{ TEXT("a rotator tuple with the wrong arity"), TEXT(
				"(event `DslBad`\n"
				"  (`self.K2_SetActorRotation` (10 20 30 40)))\n"), BlueprintDsl::ErrorCodes::PinValueRejected, FString(), {}, EntryScope(TEXT("DslBad")) },

			{ TEXT("a two-element tuple on a vector pin"), TEXT(
				"(event `DslBad`\n"
				"  (`self.K2_SetActorLocation` (1 2)))\n"), BlueprintDsl::ErrorCodes::PinValueRejected, FString(), {}, EntryScope(TEXT("DslBad")) },

			{ TEXT("a struct form naming a field the struct lacks"), TEXT(
				"(event `DslBad`\n"
				"  (`self.K2_SetActorLocation` (struct :`W` 1)))\n"), BlueprintDsl::ErrorCodes::PinValueRejected, FString(), {}, EntryScope(TEXT("DslBad")) },

			{ TEXT("a tuple on a float pin"), TEXT(
				"(event `DslBad`\n"
				"  (`self.SetActorTickInterval` (1 2 3)))\n"), BlueprintDsl::ErrorCodes::PinValueRejected, FString(), {}, EntryScope(TEXT("DslBad")) },

			// A Transform's members are MakeTransform's parameters (Location), never its fields (Translation).
			{ TEXT("a transform struct form with a field name for a member"), TEXT(
				"(event `DslBad`\n"
				"  (`KismetMathLibrary.TransformLocation` (struct :`Translation` (1 2 3)) (0 0 0)))\n"), BlueprintDsl::ErrorCodes::PinValueRejected, FString(), {}, EntryScope(TEXT("DslBad")) },

			{ TEXT("a bare class path"), TEXT(
				"(event `DslBad`\n"
				"  (`KismetSystemLibrary.PrintString` /Game/Thing))\n"), BlueprintDsl::ErrorCodes::ClassPathNeedsQuotes, TEXT("quoted string"), {}, EntryScope(TEXT("DslBad")) },

			// Call shapes.
			{ TEXT("a keyword without a value"), TEXT(
				"(event `DslBad`\n"
				"  (`KismetSystemLibrary.PrintString` :`InString`))\n"), BlueprintDsl::ErrorCodes::KeywordMissingValue, TEXT(":InString"), {}, EntryScope(TEXT("DslBad")) },

			{ TEXT("more positional arguments than pins"), TEXT(
				"(event `DslBad`\n"
				"  (if (`KismetMathLibrary.RandomBool` 1)\n"
				"    (`KismetSystemLibrary.PrintString` \"x\")))\n"), BlueprintDsl::ErrorCodes::TooManyPositionals, TEXT("positional"), {}, EntryScope(TEXT("DslBad")) },

			{ TEXT("an unknown keyword pin, with the node schema attached"), TEXT(
				"(event `DslBad`\n"
				"  (`KismetSystemLibrary.PrintString` :`NoSuchPin` 1))\n"), BlueprintDsl::ErrorCodes::UnknownPin, TEXT("\n\nSchema:\n(node `KismetSystemLibrary.PrintString`\n"), {}, EntryScope(TEXT("DslBad")) },

			{ TEXT("an unknown exec output, with the node schema attached"), TEXT(
				"(event `DslBad`\n"
				"  (`KismetSystemLibrary.PrintString` \"x\"\n"
				"    (:`nope`\n"
				"      (`KismetSystemLibrary.PrintString` \"y\"))))\n"), BlueprintDsl::ErrorCodes::UnknownExecOutput, TEXT("\n\nSchema:\n(node `KismetSystemLibrary.PrintString`\n"), {}, EntryScope(TEXT("DslBad")) },

			{ TEXT("a literal call head"), TEXT(
				"(event `DslBad`\n"
				"  (true \"x\"))\n"), BlueprintDsl::ErrorCodes::InvalidCallHead, TEXT("got: (true \"x\")"), {}, EntryScope(TEXT("DslBad")) },

			{ TEXT("a literal statement"), TEXT(
				"(event `DslBad`\n"
				"  42)\n"), BlueprintDsl::ErrorCodes::StatementNotList, TEXT("got: 42"), {}, EntryScope(TEXT("DslBad")) },

			{ TEXT("an empty expression"), TEXT(
				"(event `DslBad`\n"
				"  (`KismetSystemLibrary.PrintString` ()))\n"), BlueprintDsl::ErrorCodes::EmptyExpression, FString(), {}, EntryScope(TEXT("DslBad")) },

			// A plain leading list is a statement whose head must name a node type.
			{ TEXT("a bare word statement"), TEXT(
				"(event `DslBad`\n"
				"  (Do Thing))\n"), BlueprintDsl::ErrorCodes::NodeCreateFailed, TEXT("\"Do\""), {}, EntryScope(TEXT("DslBad")) },

			// Sugar arity.
			{ TEXT("an operator with one operand"), TEXT(
				"(event `DslBad`\n"
				"  (`self.SetActorTickInterval` (+ 1)))\n"), BlueprintDsl::ErrorCodes::SugarArity, TEXT("at least 2 arguments, got 1"), {}, EntryScope(TEXT("DslBad")) },
			{ TEXT("a comparison with three operands"), TEXT(
				"(event `DslBad`\n"
				"  (if (== 1 2 3) (`KismetSystemLibrary.PrintString` \"x\")))\n"), BlueprintDsl::ErrorCodes::SugarArity, TEXT("exactly 2 arguments, got 3"), {}, EntryScope(TEXT("DslBad")) },
			// Modulo's node has no added inputs, so a third operand has no pin.
			{ TEXT("a modulo with three operands"), TEXT(
				"(event `DslBad`\n"
				"  (`self.SetActorTickInterval` (mod 7 3 2)))\n"), BlueprintDsl::ErrorCodes::SugarArity, TEXT("exactly 2 arguments, got 3"), {}, EntryScope(TEXT("DslBad")) },

			{ TEXT("a select with two arguments"), TEXT(
				"(event `DslBad`\n"
				"  (`KismetSystemLibrary.PrintString` (select true \"a\")))\n"), BlueprintDsl::ErrorCodes::SugarArity, TEXT("index type"), {}, EntryScope(TEXT("DslBad")) },

			// Select cases name real options once, numbered without gaps.
			{ TEXT("a select case naming no option"), TEXT(
				"(event `DslBad`\n"
				"  (`KismetSystemLibrary.PrintString` (select `bool` true :`2` \"x\")))\n"), BlueprintDsl::ErrorCodes::MalformedCase, TEXT("has no option"), {}, EntryScope(TEXT("DslBad")) },
			{ TEXT("a select case named twice"), TEXT(
				"(event `DslBad`\n"
				"  (`KismetSystemLibrary.PrintString` (select `bool` true :`true` \"x\" :`true` \"y\")))\n"), BlueprintDsl::ErrorCodes::MalformedCase, TEXT("once"), {}, EntryScope(TEXT("DslBad")) },
			{ TEXT("a select with a gap in its numbered cases"), TEXT(
				"(event `DslBad`\n"
				"  (`KismetSystemLibrary.PrintString` (select `int` 0 :`0` \"x\" :`5` \"y\")))\n"), BlueprintDsl::ErrorCodes::MalformedCase, TEXT("no gaps"), {}, EntryScope(TEXT("DslBad")) },
			{ TEXT("a numbered select with one case"), TEXT(
				"(event `DslBad`\n"
				"  (`KismetSystemLibrary.PrintString` (select `int` 0 :`0` \"x\")))\n"), BlueprintDsl::ErrorCodes::MalformedCase, TEXT("at least two"), {}, EntryScope(TEXT("DslBad")) },
			{ TEXT("a select over a type that cannot index"), TEXT(
				"(event `DslBad`\n"
				"  (`KismetSystemLibrary.PrintString` (select `float` true :`false` \"a\")))\n"), BlueprintDsl::ErrorCodes::UnresolvedNodeType, TEXT("or an enum"), {}, EntryScope(TEXT("DslBad")) },

			{ TEXT("a not without an operand"), TEXT(
				"(event `DslBad`\n"
				"  (if (not)\n"
				"    (`KismetSystemLibrary.PrintString` \"x\")))\n"), BlueprintDsl::ErrorCodes::SugarArity, TEXT("exactly 1 argument, got 0"), {}, EntryScope(TEXT("DslBad")) },

			// Returns.
			{ TEXT("a return with more values than the function declares"), TEXT(
				"(fn `DslShape`\n"
				"  (return true _ 3 4))\n"), BlueprintDsl::ErrorCodes::ReturnCountMismatch, FString(), WithStructReturns, TEXT("DslShape") },

			// Stale references.
			{ TEXT("a stale reference to an unknown entry"), TEXT(
				"(event `DslBad`\n"
				"  (`self.K2_SetActorLocation` (stale `Nope` _x)))\n"), BlueprintDsl::ErrorCodes::UnknownEntry, TEXT("\"Nope\""), {}, EntryScope(TEXT("DslBad")) },

			{ TEXT("a stale reference to a name the entry never bound"), TEXT(
				"(event `DslFoo`\n"
				"  (`KismetSystemLibrary.PrintString` \"a\"))\n"
				"\n"
				"(event `DslBad`\n"
				"  (`self.K2_SetActorLocation` (stale `DslFoo` _nope)))\n"), BlueprintDsl::ErrorCodes::StaleUnknownBinding, TEXT("\"_nope\""), WholeGraph, FString() },

			{ TEXT("a stale reference as a bind value"), TEXT(
				"(event `DslBad`\n"
				"  (bind x (stale `DslBad` _y)))\n"), BlueprintDsl::ErrorCodes::StaleRefMisplaced, FString(), {}, EntryScope(TEXT("DslBad")) },

			{ TEXT("a stale reference as a tuple bind value"), TEXT(
				"(event `DslBad`\n"
				"  (bind (a b) (stale `DslBad` _y)))\n"), BlueprintDsl::ErrorCodes::StaleRefMisplaced, FString(), {}, EntryScope(TEXT("DslBad")) },

			{ TEXT("a stale reference as a statement"), TEXT(
				"(event `DslBad`\n"
				"  (stale `DslBad` _y))\n"), BlueprintDsl::ErrorCodes::StaleRefMisplaced, FString(), {}, EntryScope(TEXT("DslBad")) },

			{ TEXT("a stale reference without arguments"), TEXT(
				"(event `DslBad`\n"
				"  (`KismetSystemLibrary.PrintString` (stale)))\n"), BlueprintDsl::ErrorCodes::MalformedStaleRef, FString(), {}, EntryScope(TEXT("DslBad")) },

			// An entry outside the scoped write offers only its parameters to stale references.
			{ TEXT("a stale reference to a non-parameter of an entry outside the scope"), TEXT(
				"(event `DslBoo`\n"
				"  (`self.K2_SetActorLocation` (stale `DslKept` _tmp)))\n"), BlueprintDsl::ErrorCodes::StaleEntryOutsideScope, TEXT("\"DslKept\""), WithKeptEvent, EntryScope(TEXT("DslBoo")) },

			/** Every (bind ...) shares the entry's binding table, so this uses loop variables: each
			 *  loop registers its variable into a loop-scoped copy, while both record into the
			 *  entry-wide stale-reference table. */
			{ TEXT("a stale reference to a name bound in sibling scopes"), TEXT(
				"(event `DslFoo`\n"
				"  (for x (range 2)\n"
				"    (`KismetSystemLibrary.PrintString` \"a\"))\n"
				"  (for x (range 2)\n"
				"    (`KismetSystemLibrary.PrintString` \"b\")))\n"
				"\n"
				"(event `DslBad`\n"
				"  (`KismetSystemLibrary.PrintString` (`KismetStringLibrary.Conv_IntToString` (stale `DslFoo` x))))\n"),
				BlueprintDsl::ErrorCodes::StaleAmbiguousBinding, TEXT("sibling scopes"), WholeGraph, FString() },
		};

		RoundTrip.Register(*this);
	});
}
} // namespace BlueprintDslRoundTripDataTestScope

#endif // WITH_DEV_AUTOMATION_TESTS
