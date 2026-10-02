// Copyright Epic Games, Inc. All Rights Reserved.

#if WITH_DEV_AUTOMATION_TESTS

#include "BlueprintDslDomain.h"
#include "BlueprintDslDomainInternal.h"
#include "BlueprintDslShared.h"

#include "BlueprintActionDatabase.h"
#include "BlueprintEditorLibrary.h"
#include "EdGraph/EdGraph.h"
#include "EdGraphSchema_K2.h"
#include "Engine/Blueprint.h"
#include "Engine/BlueprintGeneratedClass.h"
#include "GameFramework/Actor.h"
#include "GraphDsl/DslForm.h"
#include "GraphDsl/DslFormatter.h"
#include "GraphDsl/DslParser.h"
#include "GraphDsl/GraphDslTestKit.h"
#include "K2Node_CallFunction.h"
#include "K2Node_Composite.h"
#include "K2Node_CustomEvent.h"
#include "K2Node_Event.h"
#include "K2Node_Knot.h"
#include "Kismet2/BlueprintEditorUtils.h"
#include "Kismet2/KismetEditorUtilities.h"
#include "Misc/AutomationTest.h"
#include "Misc/Guid.h"
#include "UObject/Package.h"

namespace BlueprintDslDomainTest
{
	constexpr EAutomationTestFlags SpecFlags =
		EAutomationTestFlags::EditorContext | EAutomationTestFlags::ProductFilter | EAutomationTestFlags::CriticalPriority;
}

// Unity builds concatenate files; scoping keeps these using-directives out of later files.
namespace BlueprintDslDomainTestScope
{

using namespace UE::GraphDsl;
using namespace UE::GraphDsl::BlueprintDsl;

// Domain integration, compile-error comparison, and incremental-operation fallback.
BEGIN_DEFINE_SPEC(FBlueprintDslDomainSpec, "GraphDsl.Blueprint.Domain", BlueprintDslDomainTest::SpecFlags)
	// Two getter binds, a shared '+' bind, and two statements keep every bind referenced twice.
	static constexpr const TCHAR* WiredDoc = TEXT(
		"(event `Wired`\n"
		"\t(bind pa (`self.GetActorLocation`))\n"
		"\t(bind pb (`self.GetActorLocation`))\n"
		"\t(bind sum (+ pa pb))\n"
		"\t(`self.SetActorLocation` (+ sum pa))\n"
		"\t(`self.SetActorLocation` (+ sum pb)))\n");
	static constexpr const TCHAR* HomeDoc = TEXT(
		"(event `Home`\n"
		"\t(`KismetSystemLibrary.PrintString` \"hi\"))\n");
	// Each getter feeds two separate statements, so the raise must keep its bind.
	static constexpr const TCHAR* TwoEventDoc = TEXT(
		"(event `A`\n"
		"\t(bind pa (`self.GetActorLocation`))\n"
		"\t(`self.SetActorLocation` pa)\n"
		"\t(`self.SetActorLocation` pa))\n"
		"(event `B`\n"
		"\t(bind pb (`self.GetActorLocation`))\n"
		"\t(`self.SetActorLocation` pb)\n"
		"\t(`self.SetActorLocation` pb))\n");

	// An override entry calling the parent implementation the base Blueprint supplies.
	static constexpr const TCHAR* ParentCallDoc = TEXT(
		"(event `self.BeginPlay`\n"
		"\t(`parent.BeginPlay`))\n");
	static constexpr const TCHAR* BeginPlayEntry = TEXT("self.BeginPlay");
	static constexpr const TCHAR* ParentCallType = TEXT("parent.BeginPlay");
	static constexpr const TCHAR* BeginPlayEvent = TEXT("ReceiveBeginPlay");

	// An asset-like scratch Blueprint using the shared fixture's package and lifetime handling.
	struct FBlueprintAssetFixture : UE::GraphDsl::TestKit::TGraphDslAssetFixture<UBlueprint>
	{
		explicit FBlueprintAssetFixture(const TCHAR* PackageName, const TCHAR* AssetName)
			: TGraphDslAssetFixture<UBlueprint>(PackageName, AssetName,
				[](UPackage* OuterPackage, const TCHAR* Name)
				{
					return FKismetEditorUtilities::CreateBlueprint(
						AActor::StaticClass(), OuterPackage, FName(Name), BPTYPE_Normal,
						UBlueprint::StaticClass(), UBlueprintGeneratedClass::StaticClass());
				})
		{
			// Palette actions for the Blueprint's own members require a non-transient package.
			Package->ClearFlags(RF_Transient);
		}
	};

	UBlueprint* Blueprint = nullptr;
	UEdGraph* EventGraph = nullptr;
	// Only the tests needing palette actions off their own Blueprint build one.
	TUniquePtr<FBlueprintAssetFixture> AssetScratch;
	// The override chain's base class; only the parent-call test builds one.
	UBlueprint* ParentBlueprint = nullptr;
	TArray<FDslForm> Raised;

	static FBlueprintDslDomain& Domain()
	{
		return FBlueprintDslDomain::Get();
	}

	static FBlueprintDslOps& Ops()
	{
		return NativeOps();
	}

	bool SetUpScratch()
	{
		const FName Name = MakeUniqueObjectName(GetTransientPackage(), UBlueprint::StaticClass(), TEXT("GraphDslDomainTestBP"));
		Blueprint = FKismetEditorUtilities::CreateBlueprint(
			AActor::StaticClass(), GetTransientPackage(), Name, BPTYPE_Normal,
			UBlueprint::StaticClass(), UBlueprintGeneratedClass::StaticClass());
		if (!TestNotNull(TEXT("scratch Blueprint created"), Blueprint))
		{
			return false;
		}
		Blueprint->SetFlags(RF_Transient);
		const TArray<FBlueprintDslGraphInfo> Infos = Ops().GetGraphInfos(Blueprint);
		if (!TestTrue(TEXT("GetGraphInfos returned target graphs"), Infos.Num() > 0))
		{
			return false;
		}
		EventGraph = Infos[0].Graph;
		return EventGraph != nullptr;
	}

	// Replaces the transient scratch with one eligible for the engine action database.
	bool SetUpAssetScratch()
	{
		if (Blueprint != nullptr)
		{
			// Let the transient one BeforeEach made go, now that nothing points at it.
			Blueprint->ClearFlags(RF_Standalone);
		}
		Blueprint = nullptr;
		EventGraph = nullptr;
		const FString PackageName = FString::Printf(
			// Hex digits only; the base64 formats can emit characters a package name should avoid.
			TEXT("/Temp/GraphDslDomainTest_%s"), *FGuid::NewGuid().ToString(EGuidFormats::Digits));
		AssetScratch = MakeUnique<FBlueprintAssetFixture>(*PackageName, TEXT("ProbeBP"));
		Blueprint = AssetScratch->Asset;
		if (!TestNotNull(TEXT("scratch asset Blueprint created"), Blueprint))
		{
			return false;
		}
		// CreateBlueprint supplies RF_Public, and the fixture's package is no longer transient.
		if (!TestTrue(TEXT("the scratch Blueprint counts as an asset"), Blueprint->IsAsset()))
		{
			return false;
		}
		const TArray<FBlueprintDslGraphInfo> Infos = Ops().GetGraphInfos(Blueprint);
		if (!TestTrue(TEXT("GetGraphInfos returned target graphs"), Infos.Num() > 0))
		{
			return false;
		}
		EventGraph = Infos[0].Graph;
		return EventGraph != nullptr;
	}

	/** Adds a dispatcher member and signature graph. The signature is required for delegate
	 * assignment nodes to create their backing event. */
	bool AddDispatcher(const FName& DispatcherName)
	{
		FEdGraphPinType DelegateType;
		DelegateType.PinCategory = UEdGraphSchema_K2::PC_MCDelegate;
		if (!TestTrue(TEXT("dispatcher variable added"),
			FBlueprintEditorUtils::AddMemberVariable(Blueprint, DispatcherName, DelegateType)))
		{
			return false;
		}
		UEdGraph* SigGraph = FBlueprintEditorUtils::CreateNewGraph(
			Blueprint, DispatcherName, UEdGraph::StaticClass(), UEdGraphSchema_K2::StaticClass());
		if (!TestNotNull(TEXT("signature graph created"), SigGraph))
		{
			return false;
		}
		SigGraph->bEditable = false;
		const UEdGraphSchema_K2* Schema = GetDefault<UEdGraphSchema_K2>();
		Schema->CreateDefaultNodesForGraph(*SigGraph);
		Schema->CreateFunctionGraphTerminators(*SigGraph, static_cast<UClass*>(nullptr));
		Schema->AddExtraFunctionFlags(SigGraph, FUNC_BlueprintCallable | FUNC_BlueprintEvent | FUNC_Public);
		Schema->MarkFunctionEntryAsEditable(SigGraph, true);
		Blueprint->DelegateSignatureGraphs.Add(SigGraph);
		FBlueprintEditorUtils::MarkBlueprintAsStructurallyModified(Blueprint);
		// The dispatcher's own actions, the assignment among them, exist only after a rebuild.
		FBlueprintActionDatabase::Get().RefreshAssetActions(Blueprint);
		return true;
	}

	bool Ready() const
	{
		return Blueprint != nullptr && EventGraph != nullptr;
	}

	int32 CustomEventCount() const
	{
		int32 Count = 0;
		for (const UEdGraphNode* Node : EventGraph->Nodes)
		{
			Count += (Node != nullptr && Node->IsA<UK2Node_CustomEvent>()) ? 1 : 0;
		}
		return Count;
	}

	bool LowerDoc(const FString& Doc)
	{
		TValueOrError<TArray<FDslForm>, FDslParseError> Parsed = FDslParser::Parse(Doc);
		if (Parsed.HasError())
		{
			AddError(FString::Printf(TEXT("parse failed: %s"), *Parsed.GetError().Message));
			return false;
		}
		TArray<FString> Warnings;
		FGraphDslError Error;
		const bool bLowered = Domain().Lower(Blueprint, FString(), Parsed.GetValue(), Warnings, Error);
		return TestTrue(FString::Printf(TEXT("lower succeeded (%s)"), *Error.FormatForModel()), bLowered);
	}

	bool RaiseAll()
	{
		Raised.Reset();
		FGraphDslError Error;
		const bool bRaised = Domain().Raise(Blueprint, FString(), Raised, Error);
		return TestTrue(FString::Printf(TEXT("raise succeeded (%s)"), *Error.FormatForModel()), bRaised);
	}

	const FDslForm* FindEntry(const FString& Name) const
	{
		for (const FDslForm& Form : Raised)
		{
			if (Form.Kind == EDslFormKind::List && Form.Items.Num() >= 2
				&& Form.Items[1].Kind == EDslFormKind::Symbol
				&& Form.Items[1].StringValue.Equals(Name, ESearchCase::CaseSensitive))
			{
				return &Form;
			}
		}
		return nullptr;
	}

	static bool IsExactBind(const FDslForm& Form)
	{
		return Form.Kind == EDslFormKind::List
			&& Form.Head().Equals(TEXT("bind"), ESearchCase::CaseSensitive)
			&& Form.Items.Num() == 3
			&& Form.Items[1].Kind == EDslFormKind::Symbol
			&& Form.Items[2].Kind == EDslFormKind::List;
	}

	static const FDslForm* FindBindByHead(const FDslForm& Entry, const FString& Head)
	{
		for (const FDslForm& Item : Entry.Items)
		{
			if (IsExactBind(Item) && Item.Items[2].Head().Equals(Head, ESearchCase::CaseSensitive))
			{
				return &Item;
			}
		}
		return nullptr;
	}

	static const FDslForm* FindBindByName(const FDslForm& Entry, const FString& Name)
	{
		for (const FDslForm& Item : Entry.Items)
		{
			if (IsExactBind(Item) && Item.Items[1].StringValue.Equals(Name, ESearchCase::CaseSensitive))
			{
				return &Item;
			}
		}
		return nullptr;
	}

	UEdGraphNode* NodeById(const FString& NodeId) const
	{
		for (const FBlueprintDslGraphInfo& Info : Ops().GetGraphInfos(Blueprint))
		{
			for (UEdGraphNode* Node : Ops().GetNodes(Info.Graph))
			{
				if (Node && Node->GetPathName().Equals(NodeId, ESearchCase::CaseSensitive))
				{
					return Node;
				}
			}
		}
		return nullptr;
	}

	UEdGraphNode* NodeByTypeId(UEdGraph* Graph, const FString& TypeId) const
	{
		for (UEdGraphNode* Node : Ops().GetNodes(Graph))
		{
			if (Ops().GetNodeInfo(Node).TypeId.Equals(TypeId, ESearchCase::CaseSensitive))
			{
				return Node;
			}
		}
		return nullptr;
	}

	TArray<FString> AllNodePaths() const
	{
		TArray<FString> Paths;
		for (const FBlueprintDslGraphInfo& Info : Ops().GetGraphInfos(Blueprint))
		{
			for (const UEdGraphNode* Node : Ops().GetNodes(Info.Graph))
			{
				if (Node)
				{
					Paths.Add(Node->GetPathName());
				}
			}
		}
		Paths.Sort();
		return Paths;
	}

	FDslForm ParseForm(const FString& Snippet)
	{
		TValueOrError<TArray<FDslForm>, FDslParseError> Parsed = FDslParser::Parse(Snippet);
		if (Parsed.HasError() || Parsed.GetValue().Num() != 1)
		{
			AddError(FString::Printf(TEXT("snippet did not parse to one form: %s"), *Snippet));
			return FDslForm::MakeList();
		}
		return Parsed.GetValue()[0];
	}

	static FGraphDslOpContext EntryCtx(const TCHAR* Entry, const TCHAR* Scope = TEXT(""))
	{
		FGraphDslOpContext Ctx;
		Ctx.Scope = Scope;
		Ctx.Entry = Entry;
		return Ctx;
	}

	bool ExpectOp(const TCHAR* What, EGraphDslOpResult Result, EGraphDslOpResult Expected)
	{
		auto Name = [](EGraphDslOpResult Value)
		{
			switch (Value)
			{
			case EGraphDslOpResult::Succeeded: return TEXT("Succeeded");
			case EGraphDslOpResult::NotImplemented: return TEXT("NotImplemented");
			default: return TEXT("Failed");
			}
		};
		return TestTrue(FString::Printf(TEXT("%s: expected %s, got %s"), What, Name(Expected), Name(Result)),
			Result == Expected);
	}

	EGraphDslOpResult CreateFromSnippet(const FGraphDslOpContext& Ctx, const FString& Snippet, FString* OutNodeId = nullptr)
	{
		FString NodeId;
		FGraphDslError Error;
		const EGraphDslOpResult Result = Domain().CreateNode(Blueprint, Ctx, TEXT("t"), ParseForm(Snippet), NodeId, Error);
		if (OutNodeId != nullptr)
		{
			*OutNodeId = NodeId;
		}
		return Result;
	}

	const FBlueprintDslPinInfo* PinOfType(const TArray<FBlueprintDslPinInfo>& Pins, const FString& TypeId)
	{
		for (const FBlueprintDslPinInfo& Pin : Pins)
		{
			if (Pin.TypeId == TypeId)
			{
				return &Pin;
			}
		}
		AddError(FString::Printf(TEXT("no pin of type '%s'"), *TypeId));
		return nullptr;
	}

	const FBlueprintDslPinInfo* PinNamed(const TArray<FBlueprintDslPinInfo>& Pins, const FString& Name)
	{
		for (const FBlueprintDslPinInfo& Pin : Pins)
		{
			if (Pin.Name.Equals(Name, ESearchCase::CaseSensitive))
			{
				return &Pin;
			}
		}
		return nullptr;
	}

	static bool HasExecPin(const FBlueprintDslNodeInfo& Info)
	{
		for (const FBlueprintDslPinInfo& Pin : Info.InputPins)
		{
			if (IsExecPin(Pin))
			{
				return true;
			}
		}
		for (const FBlueprintDslPinInfo& Pin : Info.OutputPins)
		{
			if (IsExecPin(Pin))
			{
				return true;
			}
		}
		return false;
	}

	/** The page's override node for EventName, adding one when the Blueprint has none. A freshly
	 *  created Actor Blueprint already carries the auto-spawned default event nodes. */
	UEdGraphNode* FindOrAddOverrideEvent(UBlueprint* Owner, UEdGraph* Graph, const TCHAR* EventName)
	{
		const FName Wanted(EventName);
		for (UEdGraphNode* Node : Graph->Nodes)
		{
			const UK2Node_Event* Event = Cast<UK2Node_Event>(Node);
			if (Event != nullptr && Event->bOverrideFunction && Event->EventReference.GetMemberName() == Wanted)
			{
				return Node;
			}
		}
		FGraphNodeCreator<UK2Node_Event> Creator(*Graph);
		UK2Node_Event* Added = Creator.CreateNode();
		Added->EventReference.SetExternalMember(Wanted, AActor::StaticClass());
		Added->bOverrideFunction = true;
		Creator.Finalize();
		// The skeleton must carry the event's function before a parent lookup can resolve it.
		FBlueprintEditorUtils::MarkBlueprintAsStructurallyModified(Owner);
		return Added;
	}

	/** Reparents the scratch Blueprint onto a Blueprint that implements BeginPlay. That parent
	 *  implementation is what gives the child's BeginPlay event a callable parent. */
	bool ReparentToBeginPlayOverride()
	{
		const FName Name = MakeUniqueObjectName(GetTransientPackage(), UBlueprint::StaticClass(), TEXT("GraphDslDomainTestParentBP"));
		ParentBlueprint = FKismetEditorUtilities::CreateBlueprint(
			AActor::StaticClass(), GetTransientPackage(), Name, BPTYPE_Normal,
			UBlueprint::StaticClass(), UBlueprintGeneratedClass::StaticClass());
		if (!TestNotNull(TEXT("parent Blueprint created"), ParentBlueprint))
		{
			return false;
		}
		ParentBlueprint->SetFlags(RF_Transient);
		const TArray<FBlueprintDslGraphInfo> ParentInfos = Ops().GetGraphInfos(ParentBlueprint);
		if (!TestTrue(TEXT("parent Blueprint has an event page"), ParentInfos.Num() > 0))
		{
			return false;
		}
		FindOrAddOverrideEvent(ParentBlueprint, ParentInfos[0].Graph, BeginPlayEvent);
		if (!TestTrue(TEXT("parent Blueprint compiles"), Ops().CompileBlueprint(ParentBlueprint).bSuccess))
		{
			return false;
		}
		UClass* ParentClass = ParentBlueprint->GeneratedClass;
		if (!TestNotNull(TEXT("parent generated class"), ParentClass))
		{
			return false;
		}
		UBlueprintEditorLibrary::ReparentBlueprint(Blueprint, ParentClass);
		// Reparenting recompiles the child, so re-read the page it reports.
		const TArray<FBlueprintDslGraphInfo> Infos = Ops().GetGraphInfos(Blueprint);
		if (!TestTrue(TEXT("child Blueprint has an event page"), Infos.Num() > 0))
		{
			return false;
		}
		EventGraph = Infos[0].Graph;
		return true;
	}

	// A custom event renamed onto a native parent function is a deterministic compile error.
	UEdGraphNode* AddConflictEvent(UEdGraph* Graph, const TCHAR* TypeId, const TCHAR* NativeName)
	{
		const FBlueprintDslNodeResult Event = Ops().CreateNode(Graph, TypeId, FIntPoint::ZeroValue);
		TestTrue(FString::Printf(TEXT("conflict event created (%s)"), *Event.Error), Event.bSuccess);
		UK2Node_CustomEvent* Custom = Cast<UK2Node_CustomEvent>(Event.Node);
		if (Custom != nullptr)
		{
			Custom->Modify();
			Custom->CustomFunctionName = NativeName;
		}
		return Event.Node;
	}

	// An event-wired call node whose function graph is then deleted errors on every compile.
	struct FStaleCall
	{
		FBlueprintDslPinRef EventThen;
		FBlueprintDslPinRef CallExecIn;
		bool bWired = false;
	};

	/** EventNode must already exist: creating one recompiles the skeleton class and would
	 *  invalidate the function this resolves, which is why it resolves by name here. */
	FStaleCall MakeCallSite(UEdGraphNode* EventNode, const TCHAR* FunctionName, bool bWire)
	{
		FStaleCall Result;
		UClass* Skeleton = Blueprint->SkeletonGeneratedClass
			? Blueprint->SkeletonGeneratedClass : Blueprint->GeneratedClass;
		UFunction* Function = Skeleton ? Skeleton->FindFunctionByName(FunctionName) : nullptr;
		if (!TestNotNull(FString::Printf(TEXT("%s resolves on the skeleton class"), FunctionName), Function))
		{
			return Result;
		}
		FGraphNodeCreator<UK2Node_CallFunction> Creator(*EventGraph);
		UK2Node_CallFunction* Call = Creator.CreateNode();
		Call->SetFromFunction(Function);
		Creator.Finalize();
		const FBlueprintDslNodeInfo EventInfo = Ops().GetNodeInfo(EventNode);
		const FBlueprintDslNodeInfo CallInfo = Ops().GetNodeInfo(Call);
		const FBlueprintDslPinInfo* Then = PinOfType(EventInfo.OutputPins, TEXT("Exec"));
		const FBlueprintDslPinInfo* ExecIn = PinOfType(CallInfo.InputPins, TEXT("Exec"));
		if (Then == nullptr || ExecIn == nullptr)
		{
			return Result;
		}
		Result.EventThen = Then->PinId;
		Result.CallExecIn = ExecIn->PinId;
		if (bWire)
		{
			Result.bWired = Ops().ConnectPins(Result.EventThen, Result.CallExecIn).bSuccess;
			TestTrue(TEXT("call wired to its event"), Result.bWired);
		}
		return Result;
	}
END_DEFINE_SPEC(FBlueprintDslDomainSpec)

void FBlueprintDslDomainSpec::Define()
{
	BeforeEach([this]()
	{
		SetUpScratch();
	});
	AfterEach([this]()
	{
		if (Blueprint != nullptr)
		{
			// Drop any mutation scratch a failed test left on the shared domain.
			Domain().EndMutation(Blueprint, FString(), false);
			if (AssetScratch.IsValid())
			{
				/** An asset-backed scratch was registered with the action database, so its entry
				 *  has to go with it. Left in, the entry outlives the Blueprint and the next
				 *  palette query walks spawners for a dead one. */
				FBlueprintActionDatabase::Get().ClearAssetActions(Blueprint);
			}
			// CreateBlueprint applies RF_Standalone; clear it so the scratch objects can be collected.
			Blueprint->ClearFlags(RF_Standalone);
		}
		if (ParentBlueprint != nullptr)
		{
			ParentBlueprint->ClearFlags(RF_Standalone);
		}
		if (AssetScratch.IsValid())
		{
			// Restored so nothing downstream considers this package for saving.
			AssetScratch->Package->SetDirtyFlag(false);
			AssetScratch->Package->SetFlags(RF_Transient);
			AssetScratch.Reset();
		}
		Blueprint = nullptr;
		ParentBlueprint = nullptr;
		EventGraph = nullptr;
		Raised.Reset();
	});

	Describe(TEXT("VerifyAfterMutation"), [this]()
	{
		It(TEXT("keys the compile diff on messages, so a graph retitle is not a new error"), [this]()
		{
			if (!Ready()) { return; }
			AddExpectedMessagePlain(TEXT("name conflicts with a native"), ELogVerbosity::Error,
				EAutomationExpectedMessageFlags::Contains, /*Occurrences*/ -1);
			// The conflict event copies GetOwner's return-param signature, a compiler warning.
			AddExpectedMessagePlain(TEXT("No value will be returned by reference"), ELogVerbosity::Warning,
				EAutomationExpectedMessageFlags::Contains, /*Occurrences*/ -1);
			UEdGraph* PageA = FBlueprintEditorUtils::CreateNewGraph(
				Blueprint, TEXT("PageA"), UEdGraph::StaticClass(), UEdGraphSchema_K2::StaticClass());
			FBlueprintEditorUtils::AddUbergraphPage(Blueprint, PageA);
			AddConflictEvent(PageA, TEXT("AddEvent|Custom|Doomed"), TEXT("GetOwner"));
			const FBlueprintDslCompileResult Before = Ops().CompileBlueprint(Blueprint);
			if (!TestEqual(TEXT("baseline holds the error"), Before.NodeErrors.Num(), 1))
			{
				return;
			}
			TestTrue(TEXT("baseline attributes it to PageA"),
				Before.NodeErrors[0].StartsWith(TEXT("[PageA] "), ESearchCase::CaseSensitive));

			Domain().BeginMutation(Blueprint, FString());
			FBlueprintEditorUtils::RenameGraph(PageA, TEXT("PageB"));
			FGraphDslError Error;
			TestTrue(TEXT("verification passes across the retitle"),
				Domain().VerifyAfterMutation(Blueprint, FString(), Error));
			Domain().EndMutation(Blueprint, FString(), true);

			const FBlueprintDslCompileResult After = Ops().CompileBlueprint(Blueprint);
			TestEqual(TEXT("the error persists"), After.NodeErrors.Num(), 1);
			TestTrue(TEXT("now attributed to PageB"), After.NodeErrors.Num() == 1
				&& After.NodeErrors[0].StartsWith(TEXT("[PageB] "), ESearchCase::CaseSensitive));
		});

		It(TEXT("counts error instances, so duplicating a pre-existing error still refuses"), [this]()
		{
			if (!Ready()) { return; }
			AddExpectedMessagePlain(TEXT("Could not find a function named"), ELogVerbosity::Error,
				EAutomationExpectedMessageFlags::Contains, /*Occurrences*/ -1);
			UEdGraph* Helper = FBlueprintEditorUtils::CreateNewGraph(
				Blueprint, TEXT("Helper"), UEdGraph::StaticClass(), UEdGraphSchema_K2::StaticClass());
			FBlueprintEditorUtils::AddFunctionGraph<UClass>(Blueprint, Helper, /*bIsUserCreated*/ true, nullptr);
			const FBlueprintDslNodeResult RunA = Ops().CreateNode(
				EventGraph, TEXT("AddEvent|Custom|RunA"), FIntPoint::ZeroValue);
			const FBlueprintDslNodeResult RunB = Ops().CreateNode(
				EventGraph, TEXT("AddEvent|Custom|RunB"), FIntPoint(0, 300));
			if (!TestTrue(TEXT("runner events created"), RunA.bSuccess && RunB.bSuccess))
			{
				return;
			}
			TestEqual(TEXT("fresh function compiles clean"), Ops().CompileBlueprint(Blueprint).NodeErrors.Num(), 0);
			// Two identical call sites; only the first is reachable when the baseline is captured.
			const FStaleCall Wired = MakeCallSite(RunA.Node, TEXT("Helper"), /*bWire*/ true);
			const FStaleCall Parked = MakeCallSite(RunB.Node, TEXT("Helper"), /*bWire*/ false);
			if (!Wired.bWired || Parked.CallExecIn.Node == nullptr)
			{
				return;
			}
			TestTrue(TEXT("function graph removed"), Ops().DeleteGraph(Helper).bSuccess);

			Domain().BeginMutation(Blueprint, FString());
			TestTrue(TEXT("second call site wired"), Ops().ConnectPins(Parked.EventThen, Parked.CallExecIn).bSuccess);
			FGraphDslError Error;
			TestFalse(TEXT("a second instance of a baseline message refuses"),
				Domain().VerifyAfterMutation(Blueprint, FString(), Error));
			TestTrue(TEXT("refusal is an apply failure"), Error.Kind == EGraphDslErrorKind::ApplyFailed);
			if (TestEqual(TEXT("header plus exactly the one new instance"), Error.Items.Num(), 2))
			{
				TestTrue(TEXT("header text"), Error.Items[0].Message.Equals(
					TEXT("The DSL you wrote introduced compile errors:"), ESearchCase::CaseSensitive));
				TestTrue(FString::Printf(TEXT("item is the stale call line (got: %s)"), *Error.Items[1].Message),
					Error.Items[1].Message.Contains(TEXT("Could not find a function named \"Helper\""), ESearchCase::CaseSensitive));
				TestFalse(TEXT("item line is single-line"), Error.Items[1].Message.Contains(TEXT("\n")));
			}
			Domain().EndMutation(Blueprint, FString(), false);

			// With both instances in the baseline, dropping back to one passes.
			Domain().BeginMutation(Blueprint, FString());
			TestTrue(TEXT("second call site unwired"), Ops().DisconnectPins(Parked.EventThen, Parked.CallExecIn).bSuccess);
			FGraphDslError Relaxed;
			TestTrue(TEXT("fewer instances than the baseline pass"),
				Domain().VerifyAfterMutation(Blueprint, FString(), Relaxed));
			Domain().EndMutation(Blueprint, FString(), true);
		});
	});

	Describe(TEXT("GranularOps"), [this]()
	{
		It(TEXT("escalates every operation on an unresolved node id"), [this]()
		{
			if (!Ready() || !LowerDoc(HomeDoc)) { return; }
			const FGraphDslOpContext Ctx = EntryCtx(TEXT("Home"));
			const FString Missing = TEXT("/Engine/Transient.NoSuchBP:EventGraph.K2Node_None_0");
			const FGraphDslEndpoint MissingSrc{ Missing, FString() };
			const FGraphDslEndpoint MissingDst{ Missing, TEXT("A") };
			FGraphDslError Error;
			ExpectOp(TEXT("DeleteNode"), Domain().DeleteNode(Blueprint, Ctx, Missing, Error), EGraphDslOpResult::NotImplemented);
			ExpectOp(TEXT("Connect"), Domain().Connect(Blueprint, Ctx, MissingSrc, MissingDst, Error), EGraphDslOpResult::NotImplemented);
			ExpectOp(TEXT("Disconnect"), Domain().Disconnect(Blueprint, Ctx, MissingSrc, MissingDst, Error), EGraphDslOpResult::NotImplemented);
			ExpectOp(TEXT("SetValue"), Domain().SetValue(Blueprint, Ctx, Missing, TEXT("A"), FDslForm::MakeInt(1), Error), EGraphDslOpResult::NotImplemented);
			ExpectOp(TEXT("ClearValue"), Domain().ClearValue(Blueprint, Ctx, Missing, TEXT("A"), Error), EGraphDslOpResult::NotImplemented);
			ExpectOp(TEXT("SetPosition"), Domain().SetPosition(Blueprint, Ctx, Missing, 0, 0, Error), EGraphDslOpResult::NotImplemented);
			ExpectOp(TEXT("SetNote"), Domain().SetNote(Blueprint, Ctx, Missing, TEXT("x"), Error), EGraphDslOpResult::NotImplemented);
		});

		It(TEXT("refuses every create row the lowering rules own, leaving the graph untouched"), [this]()
		{
			if (!Ready() || !LowerDoc(HomeDoc)) { return; }
			const FGraphDslOpContext Ctx = EntryCtx(TEXT("Home"));
			const TArray<FString> Before = AllNodePaths();
			const TCHAR* Rows[] = {
				TEXT("(KismetSystemLibrary.PrintString)"),           // exec pins: statement order owns the wiring
				TEXT("(+ 1 2)"),                             // shorthand expression
				TEXT("(.GetActorLocation self)"),            // component-access head
				TEXT("(KismetMathLibrary.MakeVector 1 2 3)"),      // positional arguments
				TEXT("(KismetMathLibrary.MakeVector :!label L)"),  // metadata other than :!pos
				TEXT("(KismetMathLibrary.MakeVector :!pos 5)"),    // malformed :!pos
				TEXT("(KismetMathLibrary.MakeVector :X foo)"),     // symbol values never bake
				TEXT("(KismetMathLibrary.MakeVector :X [1 2])"),   // structured values never bake
				TEXT("[1 2 3]"),                             // not a node call
				TEXT("(:X 1)"),                              // keyword head
				TEXT("(KismetMathLibrary.MakeVector :NoSuchPin 1)"), // unknown pin: half-made node removed
			};
			for (const TCHAR* Row : Rows)
			{
				FString NodeId;
				ExpectOp(Row, CreateFromSnippet(Ctx, Row, &NodeId), EGraphDslOpResult::NotImplemented);
				TestTrue(FString::Printf(TEXT("%s: no id returned"), Row), NodeId.IsEmpty());
			}
			TestEqual(TEXT("graph untouched after every refusal"), AllNodePaths(), Before);
		});

		It(TEXT("creates a pure node from keyword literals and :!pos, then deletes it"), [this]()
		{
			if (!Ready() || !LowerDoc(HomeDoc)) { return; }
			const FGraphDslOpContext Ctx = EntryCtx(TEXT("Home"));
			FString NodeId;
			FGraphDslError Error;
			if (!ExpectOp(TEXT("create"), CreateFromSnippet(Ctx,
				TEXT("(KismetMathLibrary.MakeVector :X 1.5 :!pos [100 200])"), &NodeId), EGraphDslOpResult::Succeeded))
			{
				return;
			}
			UEdGraphNode* Node = NodeById(NodeId);
			if (!TestNotNull(TEXT("created node resolves by id"), Node))
			{
				return;
			}
			const FBlueprintDslNodeInfo Info = Ops().GetNodeInfo(Node);
			TestEqual(TEXT("authored position applied"), Info.Position, FIntPoint(100, 200));
			const FBlueprintDslPinInfo* X = PinNamed(Info.InputPins, TEXT("X"));
			TestTrue(TEXT("literal landed on the pin"), X != nullptr && FCString::Atof(*X->Value) == 1.5f);
			ExpectOp(TEXT("delete"), Domain().DeleteNode(Blueprint, Ctx, NodeId, Error), EGraphDslOpResult::Succeeded);
			TestNull(TEXT("node gone"), NodeById(NodeId));
		});

		It(TEXT("refuses deleting a node with exec pins"), [this]()
		{
			if (!Ready() || !LowerDoc(HomeDoc)) { return; }
			UEdGraphNode* Print = NodeByTypeId(EventGraph, TEXT("KismetSystemLibrary.PrintString"));
			if (!TestNotNull(TEXT("PrintString node found"), Print))
			{
				return;
			}
			const FString NodeId = Print->GetPathName();
			FGraphDslError Error;
			ExpectOp(TEXT("delete"), Domain().DeleteNode(Blueprint, EntryCtx(TEXT("Home")), NodeId, Error),
				EGraphDslOpResult::NotImplemented);
			TestNotNull(TEXT("node survives"), NodeById(NodeId));
		});

		It(TEXT("refuses connect, disconnect, and value edits the statement text owns"), [this]()
		{
			if (!Ready() || !LowerDoc(WiredDoc) || !RaiseAll()) { return; }
			const FDslForm* Entry = FindEntry(TEXT("Wired"));
			const FDslForm* Sum = Entry ? FindBindByHead(*Entry, TEXT("+")) : nullptr;
			if (!TestNotNull(TEXT("the '+' bind raised"), Sum))
			{
				return;
			}
			check(Entry && Sum);
			// The node form may carry :!pos keyword pairs after the two positional references.
			const FDslForm& SumForm = Sum->Items[2];
			if (!TestTrue(TEXT("the '+' bind keeps two symbol references"), SumForm.Items.Num() >= 3
				&& SumForm.Items[1].Kind == EDslFormKind::Symbol && SumForm.Items[2].Kind == EDslFormKind::Symbol))
			{
				return;
			}
			const FDslForm* ABind = FindBindByName(*Entry, SumForm.Items[1].StringValue);
			const FDslForm* BBind = FindBindByName(*Entry, SumForm.Items[2].StringValue);
			if (!TestNotNull(TEXT("pin A's source bind"), ABind) || !TestNotNull(TEXT("pin B's source bind"), BBind))
			{
				return;
			}
			const FGraphDslOpContext Ctx = EntryCtx(TEXT("Wired"));
			const FGraphDslEndpoint FromB{ BBind->InternalNodeId, FString() };
			const FGraphDslEndpoint SumA{ Sum->InternalNodeId, TEXT("A") };
			FGraphDslError Error;
			// The destination is already wired; a reconnect must disconnect first.
			ExpectOp(TEXT("connect onto a wired pin"),
				Domain().Connect(Blueprint, Ctx, FromB, SumA, Error), EGraphDslOpResult::NotImplemented);
			// Named source-pin tokens have no granular resolution.
			ExpectOp(TEXT("connect from a named source pin"),
				Domain().Connect(Blueprint, Ctx, FGraphDslEndpoint{ BBind->InternalNodeId, TEXT("ReturnValue") }, SumA, Error),
				EGraphDslOpResult::NotImplemented);
			// The live link is from the other getter.
			ExpectOp(TEXT("disconnect an edge that is not live"),
				Domain().Disconnect(Blueprint, Ctx, FromB, SumA, Error), EGraphDslOpResult::NotImplemented);
			// Connected pins take no baked values.
			ExpectOp(TEXT("set a value on a wired pin"),
				Domain().SetValue(Blueprint, Ctx, Sum->InternalNodeId, TEXT("A"), FDslForm::MakeInt(5), Error),
				EGraphDslOpResult::NotImplemented);
			ExpectOp(TEXT("clear a wired pin"),
				Domain().ClearValue(Blueprint, Ctx, Sum->InternalNodeId, TEXT("A"), Error),
				EGraphDslOpResult::NotImplemented);
		});

		It(TEXT("escalates a disconnect whose live edge runs through a reroute knot"), [this]()
		{
			if (!Ready() || !LowerDoc(WiredDoc) || !RaiseAll()) { return; }
			const FDslForm* Entry = FindEntry(TEXT("Wired"));
			const FDslForm* Sum = Entry ? FindBindByHead(*Entry, TEXT("+")) : nullptr;
			if (!TestNotNull(TEXT("the '+' bind raised"), Sum))
			{
				return;
			}
			check(Entry && Sum);
			if (!TestTrue(TEXT("the '+' bind keeps two symbol references"), Sum->Items[2].Items.Num() >= 3
					&& Sum->Items[2].Items[1].Kind == EDslFormKind::Symbol))
			{
				return;
			}
			const FDslForm* ABind = FindBindByName(*Entry, Sum->Items[2].Items[1].StringValue);
			if (!TestNotNull(TEXT("pin A's source bind"), ABind))
			{
				return;
			}
			UEdGraphNode* SumNode = NodeById(Sum->InternalNodeId);
			UEdGraphNode* ANode = NodeById(ABind->InternalNodeId);
			if (!TestNotNull(TEXT("sum node"), SumNode) || !TestNotNull(TEXT("getter node"), ANode))
			{
				return;
			}
			UEdGraphPin* SumAPin = SumNode->FindPin(TEXT("A"), EGPD_Input);
			UEdGraphPin* AOut = ANode->FindPin(TEXT("ReturnValue"), EGPD_Output);
			if (!TestNotNull(TEXT("sum A pin"), SumAPin) || !TestNotNull(TEXT("getter output pin"), AOut))
			{
				return;
			}
			// Replace the direct edge with getter -> knot -> sum.A.
			const UEdGraphSchema_K2* Schema = GetDefault<UEdGraphSchema_K2>();
			Schema->BreakSinglePinLink(AOut, SumAPin);
			UK2Node_Knot* Knot = NewObject<UK2Node_Knot>(EventGraph);
			Knot->SetFlags(RF_Transactional);
			Knot->CreateNewGuid();
			Knot->AllocateDefaultPins();
			EventGraph->Modify();
			EventGraph->AddNode(Knot, /*bFromUI*/ false, /*bSelectNewNode*/ false);
			TestTrue(TEXT("getter wired into the knot"), Schema->TryCreateConnection(AOut, Knot->GetInputPin()));
			// The break may retype the promotable operator's pins; do not reuse the old pointer.
			SumAPin = SumNode->FindPin(TEXT("A"), EGPD_Input);
			if (!TestNotNull(TEXT("sum A pin after the break"), SumAPin))
			{
				return;
			}
			TestTrue(TEXT("knot wired into sum"), Schema->TryCreateConnection(Knot->GetOutputPin(), SumAPin));
			const FBlueprintDslNodeInfo SumInfo = Ops().GetNodeInfo(SumNode);
			const FBlueprintDslPinInfo* SumA = PinNamed(SumInfo.InputPins, TEXT("A"));
			TestTrue(TEXT("the live source is now the knot"), SumA != nullptr
				&& SumA->ConnectedPins.Num() == 1 && SumA->ConnectedPins[0].Node == Knot);

			FGraphDslError Error;
			ExpectOp(TEXT("disconnect through the knot"),
				Domain().Disconnect(Blueprint, EntryCtx(TEXT("Wired")),
					FGraphDslEndpoint{ ABind->InternalNodeId, FString() },
					FGraphDslEndpoint{ Sum->InternalNodeId, TEXT("A") }, Error),
				EGraphDslOpResult::NotImplemented);
		});

		It(TEXT("sets and clears unwired pin values, refusing symbols and unknown keys"), [this]()
		{
			if (!Ready() || !LowerDoc(HomeDoc)) { return; }
			const FGraphDslOpContext Ctx = EntryCtx(TEXT("Home"));
			FString NodeId;
			if (!ExpectOp(TEXT("create"), CreateFromSnippet(Ctx,
				TEXT("(KismetMathLibrary.MakeVector :!pos [0 400])"), &NodeId), EGraphDslOpResult::Succeeded))
			{
				return;
			}
			UEdGraphNode* Node = NodeById(NodeId);
			if (!TestNotNull(TEXT("created node resolves"), Node))
			{
				return;
			}
			const FBlueprintDslNodeInfoResult TypePins = Ops().GetNodeTypePins(EventGraph, TEXT("KismetMathLibrary.MakeVector"));
			const FBlueprintDslPinInfo* FreshX = TypePins.bSuccess ? PinNamed(TypePins.NodeInfo.InputPins, TEXT("X")) : nullptr;
			if (!TestNotNull(TEXT("fresh type default for X"), FreshX))
			{
				return;
			}
			check(FreshX);
			FGraphDslError Error;
			ExpectOp(TEXT("set a float literal"),
				Domain().SetValue(Blueprint, Ctx, NodeId, TEXT("X"), FDslForm::MakeFloat(2.5), Error),
				EGraphDslOpResult::Succeeded);
			// PinNamed returns a pointer into the info, so it must outlive the read.
			const FBlueprintDslNodeInfo Applied = Ops().GetNodeInfo(Node);
			const FBlueprintDslPinInfo* X = PinNamed(Applied.InputPins, TEXT("X"));
			TestTrue(TEXT("value applied"), X != nullptr && FCString::Atof(*X->Value) == 2.5f);
			ExpectOp(TEXT("symbols never bake"),
				Domain().SetValue(Blueprint, Ctx, NodeId, TEXT("X"), FDslForm::MakeSymbol(TEXT("foo")), Error),
				EGraphDslOpResult::NotImplemented);
			ExpectOp(TEXT("unknown keys escalate"),
				Domain().SetValue(Blueprint, Ctx, NodeId, TEXT("NoSuchPin"), FDslForm::MakeFloat(1.0), Error),
				EGraphDslOpResult::NotImplemented);
			ExpectOp(TEXT("clear back to the type default"),
				Domain().ClearValue(Blueprint, Ctx, NodeId, TEXT("X"), Error), EGraphDslOpResult::Succeeded);
			const FBlueprintDslNodeInfo Cleared = Ops().GetNodeInfo(Node);
			X = PinNamed(Cleared.InputPins, TEXT("X"));
			TestTrue(TEXT("cleared value matches a fresh node's"), X != nullptr && X->Value == FreshX->Value);
		});

		It(TEXT("refuses baking a literal onto a wildcard pin"), [this]()
		{
			if (!Ready() || !LowerDoc(HomeDoc)) { return; }
			const FBlueprintDslNodeInfoResult MakeArray = Ops().GetNodeTypePins(EventGraph, TEXT("|MakeArray"));
			TestTrue(FString::Printf(TEXT("MakeArray resolves (%s)"), *MakeArray.Error), MakeArray.bSuccess);
			const FBlueprintDslPinInfo* Element = MakeArray.bSuccess
				? PinNamed(MakeArray.NodeInfo.InputPins, TEXT("[0]")) : nullptr;
			if (!TestTrue(TEXT("MakeArray's first element pin is a wildcard"),
				Element != nullptr && Element->TypeId.Equals(TEXT("Wildcard"), ESearchCase::CaseSensitive)))
			{
				return;
			}
			const TArray<FString> Before = AllNodePaths();
			ExpectOp(TEXT("create with a wildcard literal"),
				CreateFromSnippet(EntryCtx(TEXT("Home")), TEXT("(`|MakeArray` :`[0]` 5)")),
				EGraphDslOpResult::NotImplemented);
			TestEqual(TEXT("graph untouched"), AllNodePaths(), Before);
		});

		It(TEXT("escalates after a value write reshapes the node's pins"), [this]()
		{
			if (!Ready() || !LowerDoc(HomeDoc)) { return; }
			// Discover the Format Text type id: pure, with a Format input.
			FString FormatTextId;
			for (const FString& Candidate : Ops().FindNodeTypes(EventGraph, TEXT("FormatText")).Values)
			{
				const FBlueprintDslNodeInfoResult Pins = Ops().GetNodeTypePins(EventGraph, Candidate);
				if (Pins.bSuccess && !HasExecPin(Pins.NodeInfo)
					&& PinNamed(Pins.NodeInfo.InputPins, TEXT("Format")) != nullptr)
				{
					FormatTextId = Candidate;
					break;
				}
			}
			if (!TestTrue(TEXT("a pure Format Text type was discovered"), !FormatTextId.IsEmpty()))
			{
				return;
			}
			const FGraphDslOpContext Ctx = EntryCtx(TEXT("Home"));
			FString NodeId;
			if (!ExpectOp(TEXT("create"), CreateFromSnippet(Ctx,
				FString::Printf(TEXT("(%s :!pos [0 800])"), *FormatTextId), &NodeId), EGraphDslOpResult::Succeeded))
			{
				return;
			}
			FGraphDslError Error;
			ExpectOp(TEXT("a format string that grows argument pins"),
				Domain().SetValue(Blueprint, Ctx, NodeId, TEXT("Format"), FDslForm::MakeString(TEXT("{x}")), Error),
				EGraphDslOpResult::NotImplemented);
			// The value was applied before the operation requested an entry rebuild, which replaces it.
			UEdGraphNode* Node = NodeById(NodeId);
			TestTrue(TEXT("the reshaped pin exists"), Node != nullptr
				&& PinNamed(Ops().GetNodeInfo(Node).InputPins, TEXT("x")) != nullptr);
		});

		It(TEXT("refuses an entry name naming both an event and a function graph"), [this]()
		{
			if (!Ready() || !LowerDoc(TEXT("(event `self.BeginPlay`\n\t(`KismetSystemLibrary.PrintString` \"hi\"))\n"))) { return; }
			// Resolvable while only the event carries the name.
			ExpectOp(TEXT("create before the collision"),
				CreateFromSnippet(EntryCtx(TEXT("self.BeginPlay")),
					TEXT("(KismetMathLibrary.MakeVector :X 1.0 :!pos [0 600])")),
				EGraphDslOpResult::Succeeded);
			UEdGraph* Twin = FBlueprintEditorUtils::CreateNewGraph(
				Blueprint, TEXT("self.BeginPlay"), UEdGraph::StaticClass(), UEdGraphSchema_K2::StaticClass());
			FBlueprintEditorUtils::AddFunctionGraph<UClass>(Blueprint, Twin, /*bIsUserCreated*/ true, nullptr);
			ExpectOp(TEXT("ambiguous unscoped entry"),
				CreateFromSnippet(EntryCtx(TEXT("self.BeginPlay")),
					TEXT("(KismetMathLibrary.MakeVector :X 1.0 :!pos [0 900])")),
				EGraphDslOpResult::NotImplemented);
			// The session scope disambiguates.
			ExpectOp(TEXT("scoped entry resolves"),
				CreateFromSnippet(EntryCtx(TEXT("self.BeginPlay"), TEXT("EventGraph")),
					TEXT("(KismetMathLibrary.MakeVector :X 1.0 :!pos [0 1200])")),
				EGraphDslOpResult::Succeeded);
		});
	});

	Describe(TEXT("ReconcileCommentBoxes"), [this]()
	{
		It(TEXT("escalates when a comment box spans entries"), [this]()
		{
			if (!Ready() || !LowerDoc(TwoEventDoc) || !RaiseAll()) { return; }
			/** The box-width estimate measures multi-line node titles. The missing newline glyph logs
			 * once per session, and this is the first test that measures a box. */
			AddExpectedMessagePlain(TEXT("Could not find Glyph"), ELogVerbosity::Warning,
				EAutomationExpectedMessageFlags::Contains, /*Occurrences*/ -1);
			const FDslForm* EntryA = FindEntry(TEXT("A"));
			const FDslForm* EntryB = FindEntry(TEXT("B"));
			const FDslForm* PaBind = EntryA ? FindBindByHead(*EntryA, TEXT("self.GetActorLocation")) : nullptr;
			const FDslForm* PbBind = EntryB ? FindBindByHead(*EntryB, TEXT("self.GetActorLocation")) : nullptr;
			if (!TestNotNull(TEXT("entry A getter bind"), PaBind) || !TestNotNull(TEXT("entry B getter bind"), PbBind))
			{
				return;
			}
			check(EntryA && PaBind && PbBind);
			// Reuse a copy: reconcile matching is id-keyed and ignores positions.
			TArray<FDslForm> View;
			View.Add(*EntryA);
			FGraphDslError Error;
			ExpectOp(TEXT("boxless reconcile succeeds"),
				Domain().ReconcileCommentBoxes(Blueprint, EntryCtx(TEXT("A")), View, Error),
				EGraphDslOpResult::Succeeded);
			UEdGraphNode* NodeA = NodeById(PaBind->InternalNodeId);
			UEdGraphNode* NodeB = NodeById(PbBind->InternalNodeId);
			if (!TestNotNull(TEXT("entry A node"), NodeA) || !TestNotNull(TEXT("entry B node"), NodeB))
			{
				return;
			}
			TestTrue(TEXT("shared box added"),
				Ops().AddCommentBox(EventGraph, TEXT("Shared"), { NodeA, NodeB }).bSuccess);
			ExpectOp(TEXT("a box spanning entries escalates"),
				Domain().ReconcileCommentBoxes(Blueprint, EntryCtx(TEXT("A")), View, Error),
				EGraphDslOpResult::NotImplemented);
		});

		It(TEXT("escalates when the graph holds composite nodes"), [this]()
		{
			if (!Ready() || !LowerDoc(HomeDoc) || !RaiseAll()) { return; }
			const FDslForm* Entry = FindEntry(TEXT("Home"));
			if (!TestNotNull(TEXT("entry raised"), Entry))
			{
				return;
			}
			TArray<FDslForm> View;
			View.Add(*Entry);
			UK2Node_Composite* Composite = NewObject<UK2Node_Composite>(EventGraph);
			Composite->SetFlags(RF_Transactional);
			Composite->CreateNewGuid();
			EventGraph->Modify();
			EventGraph->AddNode(Composite, /*bFromUI*/ false, /*bSelectNewNode*/ false);
			FGraphDslError Error;
			ExpectOp(TEXT("composite content escalates"),
				Domain().ReconcileCommentBoxes(Blueprint, EntryCtx(TEXT("Home")), View, Error),
				EGraphDslOpResult::NotImplemented);
		});
	});

	Describe(TEXT("UninvitedNodes"), [this]()
	{
		It(TEXT("adds no event of its own when a write binds a delegate, twice over"), [this]()
		{
			/** The add verb lowers to a plain AddDelegate. Unlike the editor's Assign convenience
			 * node it never creates a provisional backing event, and a second identical write must
			 * not add another node. */
			// The dispatcher is the Blueprint's own member, so this needs a real asset.
			if (!SetUpAssetScratch() || !AddDispatcher(TEXT("OnProbe"))) { return; }
			const TArray<FBlueprintDslGraphInfo> Pages = Ops().GetGraphInfos(Blueprint);
			if (!TestTrue(TEXT("event page after adding the dispatcher"), Pages.Num() > 0))
			{
				return;
			}
			EventGraph = Pages[0].Graph;

			const FString Doc = TEXT(
				"(event `self.BeginPlay`\n"
				"\t(add `self.OnProbe` (delegate `Handler`)))\n"
				"\n"
				"(event `Handler`)\n");

			if (!LowerDoc(Doc))
			{
				return;
			}
			const int32 AfterFirst = CustomEventCount();
			if (!LowerDoc(Doc))
			{
				return;
			}
			const int32 AfterSecond = CustomEventCount();
			TestEqual(TEXT("writing the same document twice adds no custom event"),
				AfterSecond, AfterFirst);

			// The document retains exactly one handler.
			TestEqual(TEXT("exactly the declared handler exists"), AfterFirst, 1);
		});
	});

	Describe(TEXT("SplitStructPins"), [this]()
	{
		/** Lowers Doc, splits the named input of the one node with TypeId Call, sets each leaf's
		 *  default from Leaves, and returns the raised Split entry as inline text. */
		auto SplitAndRaise = [this](const TCHAR* Doc, const TCHAR* Call, const TCHAR* Pin,
			const TArray<TPair<FString, FString>>& Leaves) -> FString
		{
			if (!Ready() || !LowerDoc(Doc))
			{
				return FString();
			}
			UEdGraphPin* Parent = nullptr;
			for (UEdGraphNode* Node : Ops().GetNodes(EventGraph))
			{
				if (Ops().GetNodeInfo(Node).TypeId == Call)
				{
					Parent = Node->FindPin(FName(Pin), EGPD_Input);
				}
			}
			if (!TestNotNull(TEXT("the struct input"), Parent))
			{
				return FString();
			}
			check(Parent);
			const UEdGraphSchema_K2* Schema = GetDefault<UEdGraphSchema_K2>();
			Schema->SplitPin(Parent, /*bNotify*/ true);
			for (const TPair<FString, FString>& Leaf : Leaves)
			{
				UEdGraphPin* LeafPin = Parent->GetOwningNode()->FindPin(
					FName(FString::Printf(TEXT("%s_%s"), Pin, *Leaf.Key)), EGPD_Input);
				if (!TestNotNull(*FString::Printf(TEXT("the split %s leaf"), *Leaf.Key), LeafPin))
				{
					return FString();
				}
				Schema->TrySetDefaultValue(*LeafPin, Leaf.Value);
			}
			if (!RaiseAll())
			{
				return FString();
			}
			const FDslForm* Entry = FindEntry(TEXT("Split"));
			return TestNotNull(TEXT("the entry raised"), Entry) ? FDslFormatter::FormatInline(*Entry) : FString();
		};

		It(TEXT("collapses split vector leaves to a tuple"), [this, SplitAndRaise]()
		{
			const FString Text = SplitAndRaise(
				TEXT("(event `Split`\n\t(`self.SetActorLocation` (1 2 3)))\n"),
				TEXT("self.SetActorLocation"), TEXT("NewLocation"),
				{ { TEXT("X"), TEXT("1") }, { TEXT("Y"), TEXT("5") }, { TEXT("Z"), TEXT("3") } });
			TestTrue(FString::Printf(TEXT("the leaves read as one vector (got: %s)"), *Text),
				Text.Contains(TEXT("(`self.SetActorLocation` (1.0 5.0 3.0))"), ESearchCase::CaseSensitive));
		});

		It(TEXT("collapses split leaves named by a make function to a struct form"), [this, SplitAndRaise]()
		{
			/** Transform's split leaves are Location/Rotation/Scale, MakeTransform's parameters
			 *  rather than its fields; the struct form spells those same names and omits the
			 *  leaves K2 left at their defaults. */
			const FString Text = SplitAndRaise(
				TEXT("(event `Split`\n\t(`self.SetActorTransform`))\n"),
				TEXT("self.SetActorTransform"), TEXT("NewTransform"),
				{ { TEXT("Location"), TEXT("1,2,3") } });
			TestTrue(FString::Printf(TEXT("the leaves read as a struct form (got: %s)"), *Text),
				Text.Contains(TEXT("(struct :`Location` (1.0 2.0 3.0))"), ESearchCase::CaseSensitive));
		});

		It(TEXT("synthesizes the break verb for a split output of a table-less struct"), [this]()
		{
			/** Margin has no native make or break function, so a split pin over it has to read
			 *  back through the struct verbs. The split itself is an editor gesture the text
			 *  cannot express, so the test performs it on the live graph after lowering. */
			if (!Ready() || !LowerDoc(TEXT(
				"(event `Split`\n"
				"\t(`self.SetActorTickInterval` 0.5))\n")))
			{
				return;
			}
			const FBlueprintDslNodeResult Made = Ops().CreateMemberNode(
				EventGraph, TEXT("Margin"), EBpMemberOpKind::MakeStruct, FIntPoint(0, 0));
			if (!TestTrue(FString::Printf(TEXT("make verb creates (%s)"), *Made.Error), Made.bSuccess))
			{
				return;
			}
			TestEqual(TEXT("the node is a struct make"),
				Ops().GetNodeInfo(Made.Node).NodeClass, FString(TEXT("K2Node_MakeStruct")));
			TestEqual(TEXT("the node reads back as the type reference"),
				Ops().GetNodeInfo(Made.Node).TypeId, FString(TEXT("Margin")));

			UEdGraphPin* StructOut = Made.Node->FindPin(FName(TEXT("Margin")), EGPD_Output);
			if (!TestNotNull(TEXT("the make node's struct output"), StructOut))
			{
				return;
			}
			GetDefault<UEdGraphSchema_K2>()->SplitPin(StructOut, /*bNotify*/ true);
			UEdGraphPin* TopLeaf = nullptr;
			for (UEdGraphPin* Pin : Made.Node->Pins)
			{
				if (Pin && Pin->ParentPin == StructOut
					&& Pin->PinName.ToString().EndsWith(TEXT("Top"), ESearchCase::CaseSensitive))
				{
					TopLeaf = Pin;
				}
			}
			if (!TestNotNull(TEXT("the split Top leaf"), TopLeaf))
			{
				return;
			}
			UEdGraphPin* Consumer = nullptr;
			for (UEdGraphNode* Node : Ops().GetNodes(EventGraph))
			{
				if (Ops().GetNodeInfo(Node).TypeId == TEXT("self.SetActorTickInterval"))
				{
					Consumer = Node->FindPin(FName(TEXT("TickInterval")), EGPD_Input);
				}
			}
			if (!TestNotNull(TEXT("the tick-interval input"), Consumer)
				|| !TestTrue(TEXT("leaf wires into the consumer"),
					GetDefault<UEdGraphSchema_K2>()->TryCreateConnection(TopLeaf, Consumer))
				|| !RaiseAll())
			{
				return;
			}
			const FDslForm* Entry = FindEntry(TEXT("Split"));
			if (!TestNotNull(TEXT("the entry raised"), Entry))
			{
				return;
			}
			// The split read binds through (break `Margin` (make `Margin` ...)).
			const FDslForm* BreakBind = nullptr;
			for (const FDslForm& Item : Entry->Items)
			{
				if (Item.Kind == EDslFormKind::List && Item.Head().Equals(TEXT("bind"), ESearchCase::CaseSensitive)
					&& Item.Items.Num() == 3 && Item.Items[2].Kind == EDslFormKind::List
					&& Item.Items[2].Head().Equals(TEXT("break"), ESearchCase::CaseSensitive))
				{
					BreakBind = &Item;
				}
			}
			if (!TestNotNull(TEXT("a bind over the break verb"), BreakBind))
			{
				return;
			}
			check(BreakBind);
			const FDslForm& BreakForm = BreakBind->Items[2];
			TestTrue(TEXT("the break names the struct type"),
				BreakForm.Items.Num() >= 3 && BreakForm.Items[1].StringValue.Equals(TEXT("Margin"), ESearchCase::CaseSensitive));
			TestTrue(TEXT("the break reads the inlined make"),
				BreakForm.Items.Last().Kind == EDslFormKind::List
					&& BreakForm.Items.Last().Head().Equals(TEXT("make"), ESearchCase::CaseSensitive));
		});
	});

	Describe(TEXT("OperatorConversions"), [this]()
	{
		It(TEXT("spells an operand the operator converts implicitly as its conversion call"), [this]()
		{
			/** Editor-made content wires an IntPoint straight into a Vector2D operand pin and lets
			 *  the compiler cast it. Rebuilding that link from the bare source would type the
			 *  operator from the IntPoint, so the read spells the cast the compiler applies. */
			if (!Ready())
			{
				return;
			}
			FEdGraphPinType PointType;
			PointType.PinCategory = UEdGraphSchema_K2::PC_Struct;
			PointType.PinSubCategoryObject = TBaseStructure<FIntPoint>::Get();
			FBlueprintEditorUtils::AddMemberVariable(Blueprint, FName(TEXT("DslPoint")), PointType);
			FBlueprintActionDatabase::Get().RefreshAssetActions(Blueprint);
			if (!LowerDoc(TEXT(
				"(event `Split`\n"
				"\t(`KismetSystemLibrary.PrintString` (`KismetStringLibrary.ToString(Vector2d)` (/ (`KismetMathLibrary.ToVector2D(IntPoint)` (`self.DslPoint`)) (`KismetMathLibrary.ToFloat(Integer)` 3)))))\n")))
			{
				return;
			}
			UEdGraphNode* Conversion = nullptr;
			for (UEdGraphNode* Node : Ops().GetNodes(EventGraph))
			{
				if (Ops().GetNodeInfo(Node).TypeId == TEXT("KismetMathLibrary.ToVector2D(IntPoint)"))
				{
					Conversion = Node;
				}
			}
			UEdGraphPin* In = Conversion ? Conversion->FindPin(FName(TEXT("InIntPoint")), EGPD_Input) : nullptr;
			UEdGraphPin* Out = Conversion ? Conversion->FindPin(UEdGraphSchema_K2::PN_ReturnValue, EGPD_Output) : nullptr;
			if (!TestNotNull(TEXT("the conversion node's pins"), In && Out ? Conversion : nullptr))
			{
				return;
			}
			check(Conversion && In && Out);
			if (!TestTrue(TEXT("the conversion is wired on both sides"), In->LinkedTo.Num() == 1 && Out->LinkedTo.Num() == 1))
			{
				return;
			}
			/** Replace the conversion with the state editor content carries: a direct link, with the
			 *  operand pin conformed to the wire's type while the node keeps its Vector2D overload. */
			UEdGraphPin* Source = In->LinkedTo[0];
			UEdGraphPin* Operand = Out->LinkedTo[0];
			Conversion->BreakAllNodeLinks();
			EventGraph->RemoveNode(Conversion);
			Source->MakeLinkTo(Operand);
			Operand->PinType = Source->PinType;
			if (!RaiseAll())
			{
				return;
			}
			const FDslForm* Entry = FindEntry(TEXT("Split"));
			const FString Text = Entry ? FDslFormatter::FormatInline(*Entry) : FString();
			TestTrue(FString::Printf(TEXT("the direct link reads inside its conversion (got: %s)"), *Text),
				Text.Contains(TEXT("(/ (`KismetMathLibrary.ToVector2D(IntPoint)` (`self.DslPoint`))"), ESearchCase::CaseSensitive));
		});

		It(TEXT("spells an operand the operator promotes by rank as its bare source"), [this]()
		{
			/** An int wired straight into a double operand ranks below it, and the engine breaks
			 *  overload ties toward the higher type, so rebuilding the bare link settles the same
			 *  double overload. The read spells no cast, and the write creates no conversion node. */
			if (!Ready())
			{
				return;
			}
			if (!LowerDoc(TEXT(
				"(event `Promote`\n"
				"\t(`self.SetActorTickInterval` (+ (`KismetMathLibrary.ToFloat(Integer)` (`KismetMathLibrary.Round` 2.5)) 1.0)))\n")))
			{
				return;
			}
			UEdGraphNode* Conversion = nullptr;
			for (UEdGraphNode* Node : Ops().GetNodes(EventGraph))
			{
				if (Ops().GetNodeInfo(Node).TypeId == TEXT("KismetMathLibrary.ToFloat(Integer)"))
				{
					Conversion = Node;
				}
			}
			UEdGraphPin* In = Conversion ? Conversion->FindPin(FName(TEXT("InInt")), EGPD_Input) : nullptr;
			UEdGraphPin* Out = Conversion ? Conversion->FindPin(UEdGraphSchema_K2::PN_ReturnValue, EGPD_Output) : nullptr;
			if (!TestNotNull(TEXT("the conversion node's pins"), In && Out ? Conversion : nullptr))
			{
				return;
			}
			check(Conversion && In && Out);
			if (!TestTrue(TEXT("the conversion is wired on both sides"), In->LinkedTo.Num() == 1 && Out->LinkedTo.Num() == 1))
			{
				return;
			}
			// The state editor content carries: a direct link, the operand pin conformed to the wire's int type.
			UEdGraphPin* Source = In->LinkedTo[0];
			UEdGraphPin* Operand = Out->LinkedTo[0];
			Conversion->BreakAllNodeLinks();
			EventGraph->RemoveNode(Conversion);
			Source->MakeLinkTo(Operand);
			Operand->PinType = Source->PinType;
			if (!RaiseAll())
			{
				return;
			}
			const FDslForm* Entry = FindEntry(TEXT("Promote"));
			const FString Text = Entry ? FDslFormatter::FormatInline(*Entry) : FString();
			TestTrue(FString::Printf(TEXT("the direct link reads as its bare source (got: %s)"), *Text),
				Text.Contains(TEXT("(+ (`KismetMathLibrary.Round` 2.5) 1.0)"), ESearchCase::CaseSensitive));
		});
	});

	Describe(TEXT("EventOverrides"), [this]()
	{
		It(TEXT("refuses an event override that already lives on another graph"), [this]()
		{
			if (!Ready()) { return; }
			/** One override node exists per event per Blueprint, and the spawner returns it from
			 *  any graph. Adopting it would move the node and wire statements across pages, so
			 *  the write must refuse instead. EndPlay has no default ghost node. */
			UEdGraph* SecondPage = FBlueprintEditorUtils::CreateNewGraph(
				Blueprint, TEXT("SecondPage"), UEdGraph::StaticClass(), UEdGraphSchema_K2::StaticClass());
			FBlueprintEditorUtils::AddUbergraphPage(Blueprint, SecondPage);
			const FBlueprintDslNodeResult Override = Ops().CreateMemberNode(
				SecondPage, TEXT("self.EndPlay"), EBpMemberOpKind::EventOverride, FIntPoint::ZeroValue);
			if (!TestTrue(FString::Printf(TEXT("override created on the second page (%s)"), *Override.Error),
				Override.bSuccess))
			{
				return;
			}
			TValueOrError<TArray<FDslForm>, FDslParseError> Parsed = FDslParser::Parse(TEXT(
				"(event `self.EndPlay`\n\t(`KismetSystemLibrary.PrintString` \"hi\"))\n"));
			if (!TestTrue(TEXT("doc parses"), Parsed.HasValue()))
			{
				return;
			}
			/** A whole-Blueprint write routes the entry to the page that owns it; the hazard is a
			 *  graph-scoped write to a page that does not. */
			TArray<FString> Warnings;
			FGraphDslError Error;
			TestFalse(TEXT("the scoped write refuses instead of adopting the foreign node"),
				Domain().Lower(Blueprint, TEXT("EventGraph"), Parsed.GetValue(), Warnings, Error));
			TestTrue(FString::Printf(TEXT("error names the conflict (got: %s)"), *Error.FormatForModel()),
				Error.FormatForModel().Contains(TEXT("already implemented"), ESearchCase::CaseSensitive));
		});

		It(TEXT("refuses bad input entry bodies with section errors"), [this]()
		{
			if (!Ready()) { return; }
			auto LowerText = [this](const TCHAR* Text, FGraphDslError& OutError) -> bool
			{
				TValueOrError<TArray<FDslForm>, FDslParseError> Parsed = FDslParser::Parse(Text);
				if (!TestTrue(TEXT("doc parses"), Parsed.HasValue()))
				{
					return true;
				}
				TArray<FString> Warnings;
				return Domain().Lower(Blueprint, TEXT("EventGraph"), Parsed.GetValue(), Warnings, OutError);
			};
			FGraphDslError PinError;
			TestFalse(TEXT("an unknown section pin refuses"), LowerText(TEXT(
				"(event `Key|F5`\n  (:`Squeezed`\n    (`KismetSystemLibrary.PrintString` \"x\")))\n"), PinError));
			TestTrue(FString::Printf(TEXT("error names the pin (got: %s)"), *PinError.FormatForModel()),
				PinError.FormatForModel().Contains(TEXT("Squeezed"), ESearchCase::CaseSensitive));
			FGraphDslError SectionError;
			TestFalse(TEXT("plain statements refuse without a section"), LowerText(TEXT(
				"(event `Key|F5`\n  (`KismetSystemLibrary.PrintString` \"x\"))\n"), SectionError));
			TestTrue(FString::Printf(TEXT("error points at sections (got: %s)"), *SectionError.FormatForModel()),
				SectionError.FormatForModel().Contains(TEXT("sections"), ESearchCase::CaseSensitive));
			FGraphDslError DeadError;
			TestFalse(TEXT("statements no section flow reaches refuse"), LowerText(TEXT(
				"(event `Key|F5`\n  (:`Pressed`)\n  (`KismetSystemLibrary.PrintString` \"x\"))\n"), DeadError));
			TestTrue(FString::Printf(TEXT("error says unreachable (got: %s)"), *DeadError.FormatForModel()),
				DeadError.FormatForModel().Contains(TEXT("unreachable"), ESearchCase::CaseSensitive));
		});

		It(TEXT("refuses entries that share a label"), [this]()
		{
			if (!Ready()) { return; }
			/** The engine allows two input-key nodes for one key; text cannot address them,
			 *  so the read refuses, and a document repeating a name refuses on the write. */
			TestTrue(TEXT("first key node"),
				Ops().CreateNode(EventGraph, TEXT("AddEvent|Key|F5"), FIntPoint::ZeroValue).bSuccess);
			TestTrue(TEXT("second key node"),
				Ops().CreateNode(EventGraph, TEXT("AddEvent|Key|F5"), FIntPoint(0, 400)).bSuccess);
			TArray<FDslForm> Forms;
			FGraphDslError ReadError;
			TestFalse(TEXT("the read refuses the shared label"),
				Domain().Raise(Blueprint, FString(), Forms, ReadError));
			TestTrue(FString::Printf(TEXT("error names the label (got: %s)"), *ReadError.FormatForModel()),
				ReadError.FormatForModel().Contains(TEXT("Key|F5"), ESearchCase::CaseSensitive));
			TValueOrError<TArray<FDslForm>, FDslParseError> Parsed = FDslParser::Parse(TEXT(
				"(event `DupA`\n  (`KismetSystemLibrary.PrintString` \"a\"))\n"
				"(event `DupA`\n  (`KismetSystemLibrary.PrintString` \"b\"))\n"));
			if (!TestTrue(TEXT("doc parses"), Parsed.HasValue()))
			{
				return;
			}
			TArray<FString> Warnings;
			FGraphDslError WriteError;
			// The document-level duplicate check upstream of the lower owns this refusal.
			TestFalse(TEXT("a duplicate entry name refuses"),
				Domain().Lower(Blueprint, TEXT("EventGraph"), Parsed.GetValue(), Warnings, WriteError));
			TestTrue(FString::Printf(TEXT("error names the duplicate (got: %s)"), *WriteError.FormatForModel()),
				WriteError.FormatForModel().Contains(TEXT("duplicate (event"), ESearchCase::CaseSensitive));
		});

	});

	Describe(TEXT("ParentCall"), [this]()
	{
		It(TEXT("writes a parent call inside an event override and reads it back"), [this]()
		{
			if (!Ready() || !ReparentToBeginPlayOverride())
			{
				return;
			}
			/** Clear the auto-spawned default events: the lower would reuse the BeginPlay one along
			 *  with its ghost note, and the write must create the entry itself. */
			for (UEdGraphNode* Node : Ops().GetNodes(EventGraph))
			{
				TestTrue(TEXT("default event node removed"), Ops().DeleteNode(Node).bSuccess);
			}
			if (!LowerDoc(ParentCallDoc) || !RaiseAll())
			{
				return;
			}
			const FDslForm* Entry = FindEntry(BeginPlayEntry);
			if (!TestNotNull(TEXT("the override entry raised"), Entry))
			{
				return;
			}
			const FDslForm* Statement = nullptr;
			for (const FDslForm& Item : Entry->Items)
			{
				if (Item.Kind == EDslFormKind::List && Item.Head().Equals(ParentCallType, ESearchCase::CaseSensitive))
				{
					Statement = &Item;
					break;
				}
			}
			TestNotNull(TEXT("the entry holds the parent call statement"), Statement);
			TestNotNull(TEXT("the graph holds the parent call node"),
				NodeByTypeId(EventGraph, ParentCallType));
		});
	});
}
} // namespace BlueprintDslDomainTestScope

#endif // WITH_DEV_AUTOMATION_TESTS
