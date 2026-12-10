// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#if WITH_DEV_AUTOMATION_TESTS

#include "ControlRig.h"
#include "ControlRigBlueprintFactory.h"
#include "ControlRigBlueprintLegacy.h"
#include "Internationalization/Internationalization.h"
#include "Misc/AutomationTest.h"
#include "Misc/FeedbackContext.h"
#include "RigVMFunctions/Execution/RigVMFunction_Sequence.h"
#include "RigVMFunctions/Math/RigVMFunction_MathFloat.h"
#include "RigVMModel/Nodes/RigVMAggregateNode.h"
#include "RigVMModel/RigVMController.h"
#include "RigVMModel/RigVMGraph.h"
#include "RigVMModel/RigVMPin.h"
#include "UObject/Package.h"

namespace UE::ControlRig::AggregatePinToolTipsTest
{
	/** True if InWord appears in InText delimited by non-identifier characters. */
	static bool ContainsWholeWord(const FString& InText, const FString& InWord)
	{
		int32 SearchFrom = 0;
		while (SearchFrom <= InText.Len() - InWord.Len())
		{
			const int32 Found = InText.Find(InWord, ESearchCase::CaseSensitive, ESearchDir::FromStart, SearchFrom);
			if (Found == INDEX_NONE)
			{
				return false;
			}
			const int32 End = Found + InWord.Len();
			const bool bStartsWord = Found == 0 || !(FChar::IsAlnum(InText[Found - 1]) || InText[Found - 1] == TCHAR('_'));
			const bool bEndsWord = End == InText.Len() || !(FChar::IsAlnum(InText[End]) || InText[End] == TCHAR('_'));
			if (bStartsWord && bEndsWord)
			{
				return true;
			}
			SearchFrom = Found + 1;
		}
		return false;
	}

	/** Reads the tooltip of InNode's pin InPinName, failing the test instead of crashing if the pin is missing. */
	static bool GetPinToolTip(FAutomationTestBase& InTest, const URigVMNode* InNode, const TCHAR* InPinName, FString& OutToolTip)
	{
		const URigVMPin* Pin = InNode->FindPin(InPinName);
		if (!InTest.TestNotNull(FString::Printf(TEXT("Node %s has pin %s"), *InNode->GetName(), InPinName), Pin))
		{
			return false;
		}
		OutToolTip = Pin->GetToolTipText().ToString();
		return true;
	}

	/** Runs the test in English, since it compares against the English property tooltips, and restores the culture afterwards. */
	struct FScopedEnglishCulture
	{
		FScopedEnglishCulture()
		{
			FInternationalization::Get().BackupCultureState(Snapshot);
			FInternationalization::Get().SetCurrentLanguageAndLocale(TEXT("en"));
		}

		~FScopedEnglishCulture()
		{
			FInternationalization::Get().RestoreCultureState(Snapshot);
		}

		FInternationalization::FCultureStateSnapshot Snapshot;
	};

	/** A transient Control Rig blueprint, discarded when the test ends. */
	struct FTestRig
	{
		FTestRig()
		{
			const FString PackageName = MakeUniqueObjectName(nullptr, UPackage::StaticClass(), FName(TEXT("/Temp/ControlRigAggregatePinToolTips"))).ToString();
			UPackage* Package = CreatePackage(*PackageName);
			UControlRigBlueprintFactory* Factory = NewObject<UControlRigBlueprintFactory>();
			Factory->ParentClass = UControlRig::StaticClass();
			Blueprint = Cast<UControlRigBlueprint>(Factory->FactoryCreateNew(UControlRigBlueprint::StaticClass(), Package, TEXT("CR_AggregatePinToolTips"), RF_Public | RF_Standalone | RF_Transient, nullptr, GWarn));
			if (Blueprint)
			{
				Controller = Blueprint->GetOrCreateController(Blueprint->GetDefaultModel());
				Graph = Blueprint->GetDefaultModel();
			}
		}

		~FTestRig()
		{
			if (Blueprint)
			{
				Blueprint->ClearFlags(RF_Standalone | RF_Public);
				Blueprint->MarkAsGarbage();
			}
		}

		UControlRigBlueprint* Blueprint = nullptr;
		URigVMController* Controller = nullptr;
		URigVMGraph* Graph = nullptr;
	};
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
	FControlRigAggregatePinToolTipsSequenceTest,
	"Animation.ControlRig.AggregatePinToolTips.Sequence",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FControlRigAggregatePinToolTipsSequenceTest::RunTest(const FString& Parameters)
{
	using namespace UE::ControlRig::AggregatePinToolTipsTest;

	FScopedEnglishCulture EnglishCulture;
	FTestRig TestRig;
	if (!TestNotNull(TEXT("The Control Rig blueprint is created"), TestRig.Controller))
	{
		return false;
	}
	URigVMUnitNode* UnitNode = TestRig.Controller->AddUnitNode(FRigVMFunction_Sequence::StaticStruct(), FRigVMStruct::ExecuteName, FVector2D::ZeroVector, TEXT("Sequence"), false);
	if (!TestNotNull(TEXT("The Sequence node is added"), UnitNode))
	{
		return false;
	}

	const FString NodeName = UnitNode->GetName();
	FString ToolTipA, ToolTipB, ToolTipExecute;
	if (!GetPinToolTip(*this, UnitNode, TEXT("A"), ToolTipA) || !GetPinToolTip(*this, UnitNode, TEXT("B"), ToolTipB) || !GetPinToolTip(*this, UnitNode, TEXT("ExecuteContext"), ToolTipExecute))
	{
		return false;
	}
	TestTrue(FString::Printf(TEXT("Two-pin Sequence: A's tooltip '%s' names A"), *ToolTipA), ContainsWholeWord(ToolTipA, TEXT("A")));
	TestTrue(FString::Printf(TEXT("Two-pin Sequence: B's tooltip '%s' names B"), *ToolTipB), ContainsWholeWord(ToolTipB, TEXT("B")));

	TArray<FString> AddedPinNames;
	for (int32 Index = 0; Index < 3; ++Index)
	{
		const FString NewPinPath = TestRig.Controller->AddAggregatePin(NodeName, FString(), FString(), false);
		FString PinNodeName, NewPinName;
		if (!TestTrue(FString::Printf(TEXT("Aggregate pin %d is added"), Index), NewPinPath.Split(TEXT("."), &PinNodeName, &NewPinName)))
		{
			return false;
		}
		AddedPinNames.Add(NewPinName);
	}
	TestEqual(TEXT("The added pins are named C, D and E"), AddedPinNames, TArray<FString>({ TEXT("C"), TEXT("D"), TEXT("E") }));

	URigVMAggregateNode* AggregateNode = Cast<URigVMAggregateNode>(TestRig.Graph->FindNodeByName(*NodeName));
	if (!TestNotNull(TEXT("The Sequence node became an aggregate node"), AggregateNode))
	{
		return false;
	}

	const TArray<FString> OutputPinNames = { TEXT("A"), TEXT("B"), TEXT("C"), TEXT("D"), TEXT("E") };
	for (const FString& PinName : OutputPinNames)
	{
		const URigVMPin* Pin = AggregateNode->FindPin(PinName);
		if (!TestNotNull(FString::Printf(TEXT("The aggregate node has pin %s"), *PinName), Pin))
		{
			continue;
		}

		const FString PinToolTip = Pin->GetToolTipText().ToString();
		TestTrue(FString::Printf(TEXT("Pin %s's tooltip '%s' names pin %s"), *PinName, *PinToolTip, *PinName), ContainsWholeWord(PinToolTip, PinName));
		for (const FString& OtherPinName : OutputPinNames)
		{
			if (OtherPinName != PinName)
			{
				TestFalse(FString::Printf(TEXT("Pin %s's tooltip '%s' does not name pin %s"), *PinName, *PinToolTip, *OtherPinName), ContainsWholeWord(PinToolTip, OtherPinName));
			}
		}
	}

	FString AggregateToolTip;
	if (GetPinToolTip(*this, AggregateNode, TEXT("A"), AggregateToolTip))
	{
		TestEqual(TEXT("Pin A keeps the property tooltip"), AggregateToolTip, ToolTipA);
	}
	if (GetPinToolTip(*this, AggregateNode, TEXT("B"), AggregateToolTip))
	{
		TestEqual(TEXT("Pin B keeps the property tooltip"), AggregateToolTip, ToolTipB);
	}
	if (GetPinToolTip(*this, AggregateNode, TEXT("C"), AggregateToolTip))
	{
		TestEqual(TEXT("Pin C reads like the property tooltip"), AggregateToolTip, ToolTipB.Replace(TEXT("result B"), TEXT("result C"), ESearchCase::CaseSensitive));
	}

	const URigVMPin* ExecutePin = AggregateNode->FindPin(TEXT("ExecuteContext"));
	if (TestNotNull(TEXT("The aggregate node has the Execute pin"), ExecutePin))
	{
		TestEqual(TEXT("The Execute pin keeps the property tooltip"), ExecutePin->GetToolTipText().ToString(), ToolTipExecute);
	}

	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
	FControlRigAggregatePinToolTipsAddTest,
	"Animation.ControlRig.AggregatePinToolTips.Add",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FControlRigAggregatePinToolTipsAddTest::RunTest(const FString& Parameters)
{
	using namespace UE::ControlRig::AggregatePinToolTipsTest;

	FScopedEnglishCulture EnglishCulture;
	FTestRig TestRig;
	if (!TestNotNull(TEXT("The Control Rig blueprint is created"), TestRig.Controller))
	{
		return false;
	}
	URigVMUnitNode* UnitNode = TestRig.Controller->AddUnitNode(FRigVMFunction_MathFloatAdd::StaticStruct(), FRigVMStruct::ExecuteName, FVector2D::ZeroVector, TEXT("Add"), false);
	if (!TestNotNull(TEXT("The Add node is added"), UnitNode))
	{
		return false;
	}

	const FString NodeName = UnitNode->GetName();
	FString ToolTipA, ToolTipB, ToolTipResult;
	if (!GetPinToolTip(*this, UnitNode, TEXT("A"), ToolTipA) || !GetPinToolTip(*this, UnitNode, TEXT("B"), ToolTipB) || !GetPinToolTip(*this, UnitNode, TEXT("Result"), ToolTipResult))
	{
		return false;
	}

	for (int32 Index = 0; Index < 2; ++Index)
	{
		if (!TestFalse(FString::Printf(TEXT("Aggregate pin %d is added"), Index), TestRig.Controller->AddAggregatePin(NodeName, FString(), FString(), false).IsEmpty()))
		{
			return false;
		}
	}

	URigVMAggregateNode* AggregateNode = Cast<URigVMAggregateNode>(TestRig.Graph->FindNodeByName(*NodeName));
	if (!TestNotNull(TEXT("The Add node became an aggregate node"), AggregateNode))
	{
		return false;
	}

	FString AggregateToolTip;
	if (GetPinToolTip(*this, AggregateNode, TEXT("A"), AggregateToolTip))
	{
		TestEqual(TEXT("Pin A keeps the property tooltip"), AggregateToolTip, ToolTipA);
	}
	if (GetPinToolTip(*this, AggregateNode, TEXT("B"), AggregateToolTip))
	{
		TestEqual(TEXT("Pin B keeps the property tooltip"), AggregateToolTip, ToolTipB);
	}
	if (GetPinToolTip(*this, AggregateNode, TEXT("Result"), AggregateToolTip))
	{
		TestEqual(TEXT("Pin Result keeps the property tooltip"), AggregateToolTip, ToolTipResult);
	}

	for (const TCHAR* PinName : { TEXT("C"), TEXT("D") })
	{
		const URigVMPin* Pin = AggregateNode->FindPin(PinName);
		if (!TestNotNull(FString::Printf(TEXT("The aggregate node has pin %s"), PinName), Pin))
		{
			continue;
		}

		const FString PinToolTip = Pin->GetToolTipText().ToString();
		TestNotEqual(FString::Printf(TEXT("Pin %s does not show pin B's tooltip"), PinName), PinToolTip, ToolTipB);
		TestTrue(FString::Printf(TEXT("Pin %s's tooltip '%s' names pin %s"), PinName, *PinToolTip, PinName), ContainsWholeWord(PinToolTip, PinName));
	}

	return true;
}

#endif // WITH_DEV_AUTOMATION_TESTS
