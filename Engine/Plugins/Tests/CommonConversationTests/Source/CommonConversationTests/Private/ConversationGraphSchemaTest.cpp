// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Misc/AutomationTest.h"

#if WITH_DEV_AUTOMATION_TESTS

#include "ConversationDatabase.h"
#include "ConversationGraph.h"
#include "ConversationGraphNode.h"
#include "ConversationGraphNode_Knot.h"
#include "ConversationScriptingTestFixture.h"
#include "ConversationScriptingTestTypes.h"
#include "EdGraph/EdGraphPin.h"
#include "EdGraph/EdGraphSchema.h"
#include "HAL/IConsoleManager.h"

BEGIN_DEFINE_SPEC(FConversationGraphSchemaSpec, "System.AI.Conversation.GraphSchema"
	, EAutomationTestFlags::EditorContext | EAutomationTestFlags::ProductFilter)

	TUniquePtr<UE::ConversationScriptingTest::FAssetSandbox> Sandbox;
	UConversationGraph* Graph = nullptr;
	IConsoleVariable* CheckForCycles = nullptr;
	bool bWasCheckingForCycles = true;

	UConversationGraphNode* AddTestTask()
	{
		return UE::ConversationScriptingTest::AddTask(*Graph, UConversationScriptingTestTask::StaticClass());
	}

	/** The schema's answer for a link from From's output pin to To's input pin, asked with the pins in the order given. */
	FPinConnectionResponse Ask(UEdGraphNode& From, UEdGraphNode& To, bool bFromInputPin)
	{
		UEdGraphPin* Out = UE::ConversationScriptingTest::OutputPinOf(From);
		UEdGraphPin* In = UE::ConversationScriptingTest::InputPinOf(To);
		return bFromInputPin ? Graph->GetSchema()->CanCreateConnection(In, Out) : Graph->GetSchema()->CanCreateConnection(Out, In);
	}

	void ExpectCycle(const TCHAR* What, UEdGraphNode& From, UEdGraphNode& To)
	{
		for (const bool bFromInputPin : { false, true })
		{
			const FPinConnectionResponse Response = Ask(From, To, bFromInputPin);
			TestTrue(FString::Printf(TEXT("%s, dragged from the %s pin, refused as a cycle: '%s'"), What
				, bFromInputPin ? TEXT("input") : TEXT("output"), *Response.Message.ToString())
				, Response.Response == CONNECT_RESPONSE_DISALLOW && Response.Message.BuildSourceString().Contains(TEXT("cycle")));
		}
	}

	void ExpectAllowed(const TCHAR* What, UEdGraphNode& From, UEdGraphNode& To)
	{
		for (const bool bFromInputPin : { false, true })
		{
			const FPinConnectionResponse Response = Ask(From, To, bFromInputPin);
			TestTrue(FString::Printf(TEXT("%s, dragged from the %s pin, allowed: '%s'"), What
				, bFromInputPin ? TEXT("input") : TEXT("output"), *Response.Message.ToString())
				, Response.Response != CONNECT_RESPONSE_DISALLOW);
		}
	}

END_DEFINE_SPEC(FConversationGraphSchemaSpec)

void FConversationGraphSchemaSpec::Define()
{
	using namespace UE::ConversationScriptingTest;

	BeforeEach([this]()
	{
		Sandbox = MakeUnique<FAssetSandbox>();
		UConversationDatabase* Database = Sandbox->CreateDatabase();
		Graph = Database ? AddGraph(*Database) : nullptr;
		TestNotNull(TEXT("Fixture graph"), Graph);
		CheckForCycles = IConsoleManager::Get().FindConsoleVariable(TEXT("ConversationEditor.CheckForCycles"));
		if (TestNotNull(TEXT("Cycle cvar"), CheckForCycles))
		{
			bWasCheckingForCycles = CheckForCycles->GetBool();
			CheckForCycles->Set(true, ECVF_SetByCode);
		}
	});

	AfterEach([this]()
	{
		if (CheckForCycles)
		{
			CheckForCycles->Set(bWasCheckingForCycles, ECVF_SetByCode);
			CheckForCycles = nullptr;
		}
		Graph = nullptr;
		Sandbox.Reset();
	});

	Describe("CanCreateConnection cycle check", [this]()
	{
		It("refuses a cycle that runs through a node's second input link", [this]()
		{
			if (!Graph || !CheckForCycles)
			{
				return;
			}
			UConversationGraphNode* First = AddTestTask();
			UConversationGraphNode* Second = AddTestTask();
			UConversationGraphNode* Join = AddTestTask();
			Link(*First, *Join);
			Link(*Second, *Join);
			ExpectCycle(TEXT("Join -> Second"), *Join, *Second);
			ExpectCycle(TEXT("Join -> First"), *Join, *First);
		});

		It("refuses a cycle through a reroute node", [this]()
		{
			if (!Graph || !CheckForCycles)
			{
				return;
			}
			UConversationGraphNode* A = AddTestTask();
			UConversationGraphNode_Knot* Knot = AddKnot(*Graph);
			UConversationGraphNode* B = AddTestTask();
			Link(*A, *Knot);
			Link(*Knot, *B);
			ExpectCycle(TEXT("B -> A through the reroute node"), *B, *A);
		});

		It("allows links around a diamond and refuses the one that closes it into a cycle", [this]()
		{
			if (!Graph || !CheckForCycles)
			{
				return;
			}
			UConversationGraphNode* Top = AddTestTask();
			UConversationGraphNode* Left = AddTestTask();
			UConversationGraphNode* Right = AddTestTask();
			UConversationGraphNode* Bottom = AddTestTask();
			UConversationGraphNode* Outside = AddTestTask();
			Link(*Top, *Left);
			Link(*Top, *Right);
			Link(*Left, *Bottom);
			ExpectAllowed(TEXT("Right -> Bottom completes the diamond"), *Right, *Bottom);
			Link(*Right, *Bottom);
			ExpectAllowed(TEXT("Outside -> Top, with the diamond below"), *Outside, *Top);
			ExpectAllowed(TEXT("Bottom -> Outside, with the diamond above"), *Bottom, *Outside);
			ExpectAllowed(TEXT("Top -> Bottom, a shortcut past the diamond"), *Top, *Bottom);
			ExpectCycle(TEXT("Bottom -> Top"), *Bottom, *Top);
		});

		It("allows a shortcut link on a chain from either pin and refuses the link back", [this]()
		{
			if (!Graph || !CheckForCycles)
			{
				return;
			}
			UConversationGraphNode* A = AddTestTask();
			UConversationGraphNode* B = AddTestTask();
			UConversationGraphNode* C = AddTestTask();
			Link(*A, *B);
			Link(*B, *C);
			ExpectAllowed(TEXT("A -> C"), *A, *C);
			ExpectCycle(TEXT("C -> A"), *C, *A);
			ExpectCycle(TEXT("B -> A"), *B, *A);
		});

		It("refuses a cycle that only a node's later output link closes", [this]()
		{
			if (!Graph || !CheckForCycles)
			{
				return;
			}
			UConversationGraphNode* Hub = AddTestTask();
			UConversationGraphNode* Dead = AddTestTask();
			UConversationGraphNode* Mid = AddTestTask();
			UConversationGraphNode* Join = AddTestTask();
			Link(*Hub, *Dead);
			Link(*Hub, *Mid);
			Link(*Mid, *Join);
			ExpectCycle(TEXT("Join -> Hub"), *Join, *Hub);
		});

		It("allows a link into a graph that already holds a cycle the link does not close", [this]()
		{
			if (!Graph || !CheckForCycles)
			{
				return;
			}
			UConversationGraphNode* X = AddTestTask();
			UConversationGraphNode* Y = AddTestTask();
			UConversationGraphNode* W = AddTestTask();
			UConversationGraphNode* Fresh = AddTestTask();
			Link(*X, *Y);
			Link(*Y, *X);
			Link(*W, *X);
			ExpectAllowed(TEXT("Fresh -> W, with the X/Y cycle downstream"), *Fresh, *W);
		});

		It("allows a cycle when ConversationEditor.CheckForCycles is off", [this]()
		{
			if (!Graph || !CheckForCycles)
			{
				return;
			}
			UConversationGraphNode* A = AddTestTask();
			UConversationGraphNode* B = AddTestTask();
			Link(*A, *B);
			CheckForCycles->Set(false, ECVF_SetByCode);
			ExpectAllowed(TEXT("B -> A with the check off"), *B, *A);
		});
	});
}

#endif // WITH_DEV_AUTOMATION_TESTS
