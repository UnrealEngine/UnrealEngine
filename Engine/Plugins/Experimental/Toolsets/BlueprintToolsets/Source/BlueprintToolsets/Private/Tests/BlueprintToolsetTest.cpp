// Copyright Epic Games, Inc. All Rights Reserved.

#include "BlueprintToolset.h"

#include "AssetToolsModule.h"
#include "Audio/ActorSoundParameterInterface.h"
#include "BlueprintEditorLibrary/BlueprintReferences.h"
#include "Components/ActorComponent.h"
#include "Components/PointLightComponent.h"
#include "Components/SphereComponent.h"
#include "Components/StaticMeshComponent.h"
#include "EdGraph/EdGraphNode.h"
#include "EdGraphNode_Comment.h"
#include "EdGraphSchema_K2.h"
#include "Editor.h"
#include "Engine/Blueprint.h"
#include "Engine/BlueprintGeneratedClass.h"
#include "Engine/Engine.h"
#include "Engine/Level.h"
#include "Engine/LevelScriptActor.h"
#include "Engine/SCS_Node.h"
#include "Engine/SimpleConstructionScript.h"
#include "Engine/StaticMeshActor.h"
#include "Engine/World.h"
#include "GameFramework/Character.h"
#include "Factories/BlueprintFactory.h"
#include "Factories/BlueprintFunctionLibraryFactory.h"
#include "Factories/BlueprintInterfaceFactory.h"
#include "GameFramework/Actor.h"
#include "GameFramework/Pawn.h"
#include "HAL/FileManager.h"
#include "IAssetTools.h"
#include "K2Node.h"
#include "K2Node_CallFunction.h"
#include "K2Node_CallParentFunction.h"
#include "K2Node_Composite.h"
#include "K2Node_CreateDelegate.h"
#include "K2Node_CustomEvent.h"
#include "K2Node_Event.h"
#include "K2Node_FunctionEntry.h"
#include "K2Node_MacroInstance.h"
#include "K2Node_VariableGet.h"
#include "K2Node_VariableSet.h"
#include "Kismet/BlueprintFunctionLibrary.h"
#include "Kismet2/BlueprintEditorUtils.h"
#include "Kismet2/KismetEditorUtilities.h"
#include "LayeredGraphLayout.h"
#include "Misc/AutomationTest.h"
#include "Misc/PackageName.h"
#include "Misc/Paths.h"
#include "ObjectTools.h"
#include "Templates/UniquePtr.h"
#include "Tests/TestAssetSandbox.h"
#include "ToolsetRegistry/ToolCallExceptionHandler.h"
#include "UObject/Package.h"
#include "UObject/UnrealType.h"

#if WITH_DEV_AUTOMATION_TESTS

BEGIN_DEFINE_SPEC(FBlueprintToolsetSpec, "AIAssistant.Toolsets.BlueprintToolsets.BlueprintToolset",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::ProductFilter
	| EAutomationTestFlags::CriticalPriority)

	// Captures the error raised by a tool call, or empty if none was raised.
	FString CaptureError(TFunction<void()> Body)
	{
		UE::ToolsetRegistry::FToolCallExceptionHandler ExceptionHandler;
		ExceptionHandler.CaptureErrorsIn(MoveTemp(Body));
		return ExceptionHandler.GetException();
	}

	// Where Blueprint fixtures are created. Some fixtures deliberately fail to compile, so they must be
	// deleted when the spec ends: a later PIE session recompiles every loaded Blueprint and its errors
	// would be attributed to whichever test is running then.
	TUniquePtr<FTestAssetSandbox> Sandbox;

	// Creates a Blueprint asset fixture in the sandbox (mirrors FActorToolsetSpec::CreateTestBlueprint).
	UBlueprint* CreateTestBlueprint(const FString& NamePrefix, UClass* ParentClass)
	{
		IAssetTools& AssetTools = FModuleManager::LoadModuleChecked<FAssetToolsModule>(TEXT("AssetTools")).Get();
		const FString Name = FTestAssetSandbox::UniqueName(*FString::Printf(TEXT("BP_BlueprintToolsetTest_%s"), *NamePrefix));
		UBlueprintFactory* Factory = NewObject<UBlueprintFactory>();
		Factory->ParentClass = ParentClass;
		return Cast<UBlueprint>(
			AssetTools.CreateAsset(Name, Sandbox->Folder(), UBlueprint::StaticClass(), Factory));
	}

	UBlueprint* CreateActorBlueprint(const FString& NamePrefix = TEXT("BP"))
	{
		return CreateTestBlueprint(NamePrefix, AActor::StaticClass());
	}

	// Bound events resolve the component through its SCS template and the skeleton's variable, hence the compile.
	USphereComponent* AddSphereComponent(UBlueprint* Blueprint)
	{
		USCS_Node* Node = Blueprint->SimpleConstructionScript->CreateNode(USphereComponent::StaticClass(), TEXT("TestSphere"));
		Blueprint->SimpleConstructionScript->AddNode(Node);
		FKismetEditorUtilities::CompileBlueprint(Blueprint);
		return Cast<USphereComponent>(Node->ComponentTemplate);
	}

	UBlueprint* CreateInterfaceBlueprint(const FString& NamePrefix)
	{
		IAssetTools& AssetTools = FModuleManager::LoadModuleChecked<FAssetToolsModule>(TEXT("AssetTools")).Get();
		const FString Name = FTestAssetSandbox::UniqueName(*FString::Printf(TEXT("BPI_BlueprintToolsetTest_%s"), *NamePrefix));
		UBlueprint* Blueprint = Cast<UBlueprint>(AssetTools.CreateAsset(
			Name, Sandbox->Folder(), UBlueprint::StaticClass(), NewObject<UBlueprintInterfaceFactory>()));
		UBlueprintToolset::CompileBlueprint(Blueprint, false);
		return Blueprint;
	}

	// Creates a Blueprint of a type the asset factories for actor Blueprints do not make, such as a function or macro library.
	UBlueprint* CreateTypedBlueprint(const FString& NamePrefix, UClass* ParentClass, EBlueprintType Type)
	{
		const FString Name = FTestAssetSandbox::UniqueName(*FString::Printf(TEXT("BP_BlueprintToolsetTest_%s"), *NamePrefix));
		UPackage* Package = CreatePackage(*(Sandbox->Folder() / Name));
		return FKismetEditorUtilities::CreateBlueprint(ParentClass, Package, FName(*Name), Type,
			UBlueprint::StaticClass(), UBlueprintGeneratedClass::StaticClass());
	}

	// Adds a member variable spelled TypeName and returns the type it was created with, or unset if none was.
	TOptional<FEdGraphPinType> AddedVariableType(UBlueprint* Blueprint, const FString& Name, const FString& TypeName,
		const FBlueprintAddVariableOptions& Options = FBlueprintAddVariableOptions())
	{
		const FString Error = CaptureError([Blueprint, &Name, &TypeName, &Options]() { UBlueprintToolset::AddVariable(Blueprint, Name, TypeName, Options); });
		TestEqual(FString::Printf(TEXT("%s: no error"), *TypeName), Error, FString());
		return UBlueprintEditorLibrary::GetMemberVariableType(Blueprint, Name);
	}

	void ExpectTerminalType(const FString& What, const TOptional<FEdGraphPinType>& Type, FName Category, const UObject* Object)
	{
		if (!TestTrue(FString::Printf(TEXT("%s: variable exists"), *What), Type.IsSet()))
		{
			return;
		}
		TestEqual(FString::Printf(TEXT("%s: category"), *What), Type->PinCategory, Category);
		TestEqual(FString::Printf(TEXT("%s: type object"), *What), static_cast<const UObject*>(Type->PinSubCategoryObject.Get()), Object);
		TestEqual(FString::Printf(TEXT("%s: container"), *What), Type->ContainerType, EPinContainerType::None);
	}

	UEdGraph* EventGraph(UBlueprint* Blueprint)
	{
		return UBlueprintToolset::GetGraph(Blueprint, TEXT("EventGraph"));
	}

	// Returns the first reference whose palette entry is MenuText, or empty if none.
	FString ReferenceForPaletteEntry(UEdGraph* Graph, const FString& MenuText)
	{
		const TArray<FBlueprintNodeReferenceMatch> Matches = UBlueprintEditorLibrary::FindReferencesForPaletteEntry(Graph, MenuText);
		return Matches.IsEmpty() ? FString() : Matches[0].Reference;
	}

	// Returns a named pin from NodeInfo's input or output pins, or an empty PinInfo if absent.
	FBlueprintPinInfo FindPin(const FBlueprintNodeInfo& NodeInfo, const FString& Name, bool bInput)
	{
		const TArray<FBlueprintPinInfo>& Pins = bInput ? NodeInfo.InputPins : NodeInfo.OutputPins;
		for (const FBlueprintPinInfo& Pin : Pins)
		{
			if (Pin.Name == Name)
			{
				return Pin;
			}
		}
		return FBlueprintPinInfo();
	}

	FBlueprintNodeInfo NodeInfo(UEdGraphNode* Node)
	{
		return UBlueprintToolset::GetNodeInfos({Node})[0];
	}

	// Wires a Create Event node's OutputDelegate to CallSearch's DelegatePinName input; returns
	// the Create Event node.
	UK2Node_CreateDelegate* CreateEventBoundToCall(
		UEdGraph* Graph, const FString& CallSearch, const FString& DelegatePinName)
	{
		const FString CallReference = ReferenceForPaletteEntry(Graph, CallSearch);
		UEdGraphNode* CreateEventNode = UBlueprintToolset::CreateNode(
			Graph, TEXT("|CreateDelegate"), FIntPoint::ZeroValue);
		UEdGraphNode* CallNode = UBlueprintToolset::CreateNode(Graph, CallReference, FIntPoint(400, 0));
		const FBlueprintPinInfo OutputDelegatePin = FindPin(NodeInfo(CreateEventNode), TEXT("OutputDelegate"), false);
		const FBlueprintPinInfo DelegateInputPin = FindPin(NodeInfo(CallNode), DelegatePinName, true);
		UBlueprintToolset::ConnectPins(OutputDelegatePin.PinId, DelegateInputPin.PinId);
		return Cast<UK2Node_CreateDelegate>(CreateEventNode);
	}

	struct FProbeSnapshot
	{
		int32 NodeCount = 0;
		int32 GraphCount = 0;
		EBlueprintStatus Status = BS_Unknown;
		bool bDirty = false;
	};

	FProbeSnapshot SnapshotBlueprint(UBlueprint* Blueprint)
	{
		FProbeSnapshot Snapshot;
		TArray<UEdGraph*> Graphs;
		Blueprint->GetAllGraphs(Graphs);
		Snapshot.GraphCount = Graphs.Num();
		for (const UEdGraph* Graph : Graphs)
		{
			Snapshot.NodeCount += Graph->Nodes.Num();
		}
		Snapshot.Status = Blueprint->Status;
		Snapshot.bDirty = Blueprint->GetOutermost()->IsDirty();
		return Snapshot;
	}

	// Compiles and clears the dirty flag so a probe's side effects are the only change.
	void SettleBlueprint(UBlueprint* Blueprint)
	{
		FKismetEditorUtilities::CompileBlueprint(Blueprint);
		Blueprint->GetOutermost()->SetDirtyFlag(false);
		TestEqual(TEXT("Settled status"), Blueprint->Status, BS_UpToDate);
		TestFalse(TEXT("Settled package clean"), Blueprint->GetOutermost()->IsDirty());
	}

	// Probes palette id TypeId and checks the Blueprint is exactly as it was and the probe found pins.
	void ExpectProbeLeavesNothing(UBlueprint* Blueprint, UEdGraph* Graph, const FString& TypeId)
	{
		const FProbeSnapshot Before = SnapshotBlueprint(Blueprint);
		const FBlueprintNodeInfo Info = UBlueprintToolset::GetNodeTypePinsByPaletteId(Graph, TypeId);
		const FProbeSnapshot After = SnapshotBlueprint(Blueprint);
		TestTrue(FString::Printf(TEXT("%s: probe reports pins"), *TypeId), Info.InputPins.Num() + Info.OutputPins.Num() > 0);
		TestEqual(FString::Printf(TEXT("%s: node count"), *TypeId), After.NodeCount, Before.NodeCount);
		TestEqual(FString::Printf(TEXT("%s: graph count"), *TypeId), After.GraphCount, Before.GraphCount);
		TestEqual(FString::Printf(TEXT("%s: status"), *TypeId), After.Status, Before.Status);
		TestEqual(FString::Printf(TEXT("%s: dirty"), *TypeId), After.bDirty, Before.bDirty);
	}

END_DEFINE_SPEC(FBlueprintToolsetSpec)

void FBlueprintToolsetSpec::Define()
{
	BeforeAll([this]()
	{
		Sandbox = MakeUnique<FTestAssetSandbox>(TEXT("BlueprintToolsetSpecTemp"));
	});

	AfterAll([this]()
	{
		Sandbox.Reset();
	});

	// -------------------------------------------------------------------------
	// Creation / compilation / graph listing
	// -------------------------------------------------------------------------

	Describe(TEXT("Create"), [this]()
	{
		It(TEXT("creates a Blueprint asset with the given parent class"), [this]()
		{
			UBlueprint* Blueprint = CreateActorBlueprint();
			if (TestNotNull(TEXT("Created"), Blueprint))
			{
				check(Blueprint);
				TestNotNull(TEXT("Generated class is an Actor subclass"), Blueprint->GeneratedClass.Get());
				TestTrue(TEXT("CDO is an Actor"), Blueprint->GeneratedClass->GetDefaultObject()->IsA<AActor>());
			}
		});

		It(TEXT("raises for a non-UObject asset type"), [this]()
		{
			const FString Error = CaptureError([&]() { UBlueprintToolset::Create(TEXT("/Engine/Transient"), TEXT("BadType"), nullptr); });
			TestFalse(TEXT("Raises"), Error.IsEmpty());
		});

		It(TEXT("creates via the real Create() entry point at a validated path, and raises on a duplicate name"), [this]()
		{
			// UBlueprintToolset::Create validates its path (UToolsetLibrary::ValidateAssetPath
			// rejects /Engine/Transient), so this needs a real mounted root, unlike the other
			// Create-block fixtures which go straight through IAssetTools.
			const FString MountPoint = TEXT("/BlueprintToolsetCreateTest/");
			const FString MountDir = FPaths::AutomationTransientDir() / TEXT("BlueprintToolsetCreateTest");
			IFileManager::Get().MakeDirectory(*MountDir, true);
			FPackageName::RegisterMountPoint(MountPoint, MountDir);

			UBlueprint* Blueprint = UBlueprintToolset::Create(MountPoint, TEXT("MyBlueprint"), AActor::StaticClass());
			TestNotNull(TEXT("Created via Create()"), Blueprint);

			const FString Error = CaptureError([&]() { UBlueprintToolset::Create(MountPoint, TEXT("MyBlueprint"), AActor::StaticClass()); });
			TestTrue(TEXT("Duplicate raises"), Error.Contains(TEXT("already exists")));

			if (Blueprint) { ObjectTools::ForceDeleteObjects({Blueprint}, false); }
			GEngine->ForceGarbageCollection(true);
			FPackageName::UnRegisterMountPoint(MountPoint, MountDir);
		});
	});

	Describe(TEXT("CompileBlueprint"), [this]()
	{
		It(TEXT("compiles a dirty Blueprint to up-to-date"), [this]()
		{
			UBlueprint* Blueprint = CreateActorBlueprint();
			UEdGraph* Graph = EventGraph(Blueprint);
			UEdGraphNode* PrintNode = UBlueprintToolset::CreateNode(Graph, TEXT("KismetSystemLibrary.PrintString"), FIntPoint(200, 200));
			UEdGraphNode* TickEvent = UBlueprintToolset::FindNodes(Graph)[2];
			UBlueprintToolset::ConnectPins(
				FindPin(NodeInfo(TickEvent), TEXT("then"), false).PinId,
				FindPin(NodeInfo(PrintNode), TEXT("execute"), true).PinId);
			UBlueprintToolset::CompileBlueprint(Blueprint, false);
			TestEqual(TEXT("Up to date"), (int32)Blueprint->Status, (int32)BS_UpToDate);
		});

		It(TEXT("raises with compile errors on failure"), [this]()
		{
			UBlueprint* Blueprint = CreateActorBlueprint();
			UEdGraph* Graph = EventGraph(Blueprint);
			// A graph with an unconnected required pin (Cast node with no target) reliably fails.
			UEdGraphNode* Cast = UBlueprintToolset::CreateNode(Graph, TEXT("cast Actor"), FIntPoint::ZeroValue);
			UEdGraphNode* TickEvent = UBlueprintToolset::FindNodes(Graph)[2];
			UBlueprintToolset::ConnectPins(
				FindPin(NodeInfo(TickEvent), TEXT("then"), false).PinId,
				FindPin(NodeInfo(Cast), TEXT("execute"), true).PinId);
			// The compile is expected to genuinely fail (that is what this test exercises), so
			// the compiler's own error logging must be pre-registered - an unregistered Error-
			// severity log line fails the Automation test regardless of the assertions below.
			AddExpectedErrorPlain(TEXT("is undetermined"), EAutomationExpectedErrorFlags::Contains, -1);
			AddExpectedErrorPlain(TEXT("is invalid"), EAutomationExpectedErrorFlags::Contains, -1);
			const FString Error = CaptureError([&]() { UBlueprintToolset::CompileBlueprint(Blueprint, false); });
			TestTrue(TEXT("Raises"), Error.Contains(TEXT("Compile Errors")));
			// The message body must be the node's real compiler diagnostic (UEdGraphNode::ErrorMsg,
			// which is what the compiler's own error log lines above are built from), not the
			// node-comment-bubble text (UBlueprintEditorLibrary::GetNodeComment), which is empty
			// here since this node has no user-authored comment.
			TestTrue(TEXT("Includes the real compiler diagnostic, not empty comment text"),
				Error.Contains(TEXT("is undetermined")) || Error.Contains(TEXT("is invalid")));
		});
	});

	Describe(TEXT("Compile"), [this]()
	{
		It(TEXT("ReportsNonNodeErrorsAndWarnings"), [this]()
		{
			// A member variable fails a function library's compile with an error attached to the Blueprint, not to a node.
			IAssetTools& AssetTools = FModuleManager::LoadModuleChecked<FAssetToolsModule>(TEXT("AssetTools")).Get();
			UBlueprint* Broken = Cast<UBlueprint>(AssetTools.CreateAsset(FTestAssetSandbox::UniqueName(TEXT("BPFL_BlueprintToolsetTest_NonNodeError")),
				Sandbox->Folder(), UBlueprint::StaticClass(), NewObject<UBlueprintFunctionLibraryFactory>()));
			if (!TestNotNull(TEXT("the function library"), Broken))
			{
				return;
			}
			check(Broken);
			AddExpectedErrorPlain(TEXT("cannot be declared in FunctionLibrary"), EAutomationExpectedErrorFlags::Contains, -1);
			FBlueprintEditorUtils::AddMemberVariable(Broken, TEXT("Unwanted"), FEdGraphPinType(UEdGraphSchema_K2::PC_Boolean, NAME_None, nullptr, EPinContainerType::None, false, FEdGraphTerminalType()));
			const FString Error = CaptureError([Broken]() { UBlueprintToolset::CompileBlueprint(Broken, false); });
			TestTrue(FString::Printf(TEXT("the error names the variable's problem (got: %s)"), *Error),
				Error.Contains(TEXT("Unwanted")) && Error.Contains(TEXT("cannot be declared in FunctionLibrary")));
			int32 Occurrences = 0;
			for (int32 Index = Error.Find(TEXT("cannot be declared in FunctionLibrary")); Index != INDEX_NONE;
				Index = Error.Find(TEXT("cannot be declared in FunctionLibrary"), ESearchCase::IgnoreCase, ESearchDir::FromStart, Index + 1))
			{
				++Occurrences;
			}
			TestEqual(FString::Printf(TEXT("the error is listed once (got: %s)"), *Error), Occurrences, 1);

			// Expose on Spawn without Instance Editable warns about the variable, not about a node.
			UBlueprint* Warned = CreateActorBlueprint(TEXT("NonNodeWarning"));
			AddExpectedMessagePlain(TEXT("Expose on Spawn"), EAutomationExpectedMessageFlags::Contains, -1);
			FBlueprintEditorUtils::AddMemberVariable(Warned, TEXT("Spawned"), FEdGraphPinType(UEdGraphSchema_K2::PC_Real, UEdGraphSchema_K2::PC_Float, nullptr, EPinContainerType::None, false, FEdGraphTerminalType()));
			FBlueprintEditorUtils::SetBlueprintVariableMetaData(Warned, TEXT("Spawned"), nullptr, FBlueprintMetadata::MD_ExposeOnSpawn, TEXT("true"));
			TArray<FString> Messages;
			const FString WarningError = CaptureError([&Messages, Warned]() { Messages = UBlueprintToolset::CompileBlueprint(Warned, false); });
			TestTrue(FString::Printf(TEXT("warnings alone do not raise (got: %s)"), *WarningError), WarningError.IsEmpty());
			const FString Joined = FString::Join(Messages, TEXT("\n"));
			TestEqual(FString::Printf(TEXT("the warning is returned once (got: %s)"), *Joined),
				Messages.FilterByPredicate([](const FString& Message) { return Message.Contains(TEXT("Expose on Spawn")); }).Num(), 1);
			TestTrue(FString::Printf(TEXT("the warning is marked as one (got: %s)"), *Joined),
				Messages.ContainsByPredicate([](const FString& Message) { return Message.StartsWith(TEXT("Warning: ")) && Message.Contains(TEXT("Spawned")); }));

			const FString AsError = CaptureError([Warned]() { UBlueprintToolset::CompileBlueprint(Warned, true); });
			TestTrue(FString::Printf(TEXT("warnings as errors raises with the warning (got: %s)"), *AsError),
				AsError.Contains(TEXT("Expose on Spawn")) && AsError.Contains(TEXT("Spawned")));
		});

		It(TEXT("KeepsPlacedActorsWhenItsTransactionIsUndone"), [this]()
		{
			UBlueprint* Blueprint = CreateActorBlueprint(TEXT("PlacedUndo"));
			UBlueprintToolset::CompileBlueprint(Blueprint, false);
			UWorld* World = GEditor ? GEditor->GetEditorWorldContext().World() : nullptr;
			if (!TestNotNull(TEXT("the editor world"), World) || !TestNotNull(TEXT("the generated class"), Blueprint->GeneratedClass.Get()))
			{
				return;
			}
			check(World && GEditor);
			const auto Placed = [World, Blueprint]()
			{
				TArray<AActor*> Actors;
				for (AActor* Actor : World->PersistentLevel ? World->PersistentLevel->Actors : TArray<TObjectPtr<AActor>>())
				{
					if (IsValid(Actor) && Actor->IsA(Blueprint->GeneratedClass))
					{
						Actors.Add(Actor);
					}
				}
				return Actors;
			};
			for (int32 Index = 0; Index < 3; ++Index)
			{
				World->SpawnActor<AActor>(Blueprint->GeneratedClass);
			}
			if (!TestEqual(TEXT("three placed"), Placed().Num(), 3))
			{
				return;
			}
			// As a script does: change the Blueprint and compile it inside one transaction, then undo that.
			GEditor->BeginTransaction(INVTEXT("Compile inside a transaction"));
			FBlueprintEditorUtils::AddMemberVariable(Blueprint, TEXT("Added"), FEdGraphPinType(UEdGraphSchema_K2::PC_Boolean, NAME_None, nullptr, EPinContainerType::None, false, FEdGraphTerminalType()));
			UBlueprintToolset::CompileBlueprint(Blueprint, false);
			GEditor->EndTransaction();
			GEditor->UndoTransaction();
			TestEqual(TEXT("still three placed after undo"), Placed().Num(), 3);
			for (AActor* Actor : Placed())
			{
				World->DestroyActor(Actor);
			}
		});

		It(TEXT("ReturnsNothingForACleanCompile"), [this]()
		{
			UBlueprint* Blueprint = CreateActorBlueprint(TEXT("CleanCompile"));
			TArray<FString> Messages;
			const FString Error = CaptureError([&Messages, Blueprint]() { Messages = UBlueprintToolset::CompileBlueprint(Blueprint, true); });
			TestTrue(FString::Printf(TEXT("no error (got: %s)"), *Error), Error.IsEmpty());
			TestEqual(FString::Printf(TEXT("no messages (got: %s)"), *FString::Join(Messages, TEXT("\n"))), Messages.Num(), 0);
		});

		It(TEXT("KeepsAMessageWhoseFirstWordStartsWithItsSeverity"), [this]()
		{
			// A custom event named like a parent Blueprint's function fails with "<event name> name conflicts with a '<class>' function".
			UBlueprint* Parent = CreateActorBlueprint(TEXT("SeverityWordParent"));
			if (!TestNotNull(TEXT("the parent's function"), UBlueprintToolset::AddFunctionGraph(Parent, TEXT("ErrorHandler"), {})))
			{
				return;
			}
			UBlueprintToolset::CompileBlueprint(Parent, false);
			if (!TestNotNull(TEXT("the parent's class"), Parent->GeneratedClass.Get()))
			{
				return;
			}
			UBlueprint* Child = CreateTestBlueprint(TEXT("SeverityWordChild"), Parent->GeneratedClass);
			UEdGraph* Graph = EventGraph(Child);
			if (!TestNotNull(TEXT("the child's event graph"), Graph))
			{
				return;
			}
			check(Graph);
			UK2Node_CustomEvent* Event = NewObject<UK2Node_CustomEvent>(Graph);
			Event->CustomFunctionName = TEXT("ErrorHandler");
			Event->CreateNewGuid();
			Graph->AddNode(Event, false, false);
			Event->AllocateDefaultPins();
			AddExpectedErrorPlain(TEXT("name conflicts with"), EAutomationExpectedErrorFlags::Contains, -1);
			TArray<FString> Messages;
			const FString Error = CaptureError([&Messages, Child]() { Messages = UBlueprintToolset::CompileBlueprint(Child, false); });
			// Echoed as information: an assertion that quoted the compiler's text could be taken for an expected error.
			AddInfo(FString::Printf(TEXT("compile messages: %s"), *FString::Join(Messages, TEXT(" | "))));
			TestTrue(TEXT("the message keeps the event's whole name"),
				Messages.Contains(TEXT("Error: ErrorHandler name conflicts with a '") + Parent->GeneratedClass->GetName() + TEXT("' function")));
			TestTrue(TEXT("and so does the raised error"), Error.Contains(TEXT("Error: ErrorHandler name conflicts")));
		});
	});

	Describe(TEXT("NodeTypeLookup"), [this]()
	{
		It(TEXT("LooksUpNodeTypesInAGraphWhoseBlueprintHasNoClass"), [this]()
		{
			UBlueprint* Blueprint = CreateActorBlueprint(TEXT("NoClass"));
			UEdGraph* Graph = EventGraph(Blueprint);
			if (!TestNotNull(TEXT("the event graph"), Graph))
			{
				return;
			}
			TGuardValue<TSubclassOf<UObject>> NoSkeleton(Blueprint->SkeletonGeneratedClass, nullptr);
			TGuardValue<TSubclassOf<UObject>> NoGenerated(Blueprint->GeneratedClass, nullptr);
			AddExpectedErrorPlain(TEXT("has no generated class"), EAutomationExpectedErrorFlags::Contains, -1);
			const TPair<const TCHAR*, TFunction<void()>> Lookups[] =
			{
				{ TEXT("FindNodeReferences"), [Graph]() { UBlueprintToolset::FindNodeReferences(Graph, TEXT("PrintString"), {}); } },
				{ TEXT("FindNodeTypes"), [Graph]() { UBlueprintToolset::FindNodeTypes(Graph, TEXT("PrintString"), {}); } },
				{ TEXT("FindNodeCategories"), [Graph]() { UBlueprintToolset::FindNodeCategories(Graph, {}, {}); } },
				{ TEXT("FindReferencesForPaletteEntry"), [Graph]() { UBlueprintToolset::FindReferencesForPaletteEntry(Graph, TEXT("Print String")); } },
				{ TEXT("GetNodeTypePins"), [Graph]() { UBlueprintToolset::GetNodeTypePins(Graph, TEXT("KismetSystemLibrary.PrintString")); } },
				{ TEXT("GetNodeTypePinsByPaletteId"), [Graph]() { UBlueprintToolset::GetNodeTypePinsByPaletteId(Graph, TEXT("Development|PrintString")); } },
			};
			for (const TPair<const TCHAR*, TFunction<void()>>& Lookup : Lookups)
			{
				const FString Error = CaptureError(Lookup.Value);
				TestTrue(FString::Printf(TEXT("%s refuses, naming the missing class (got: %s)"), Lookup.Key, *Error), Error.Contains(TEXT("has no generated class")));
			}
		});
	});

	Describe(TEXT("GetDefaultObject/GetGraph/ListGraphs"), [this]()
	{
		It(TEXT("GetDefaultObject returns the generated class's CDO"), [this]()
		{
			UBlueprint* Blueprint = CreateActorBlueprint();
			UObject* Cdo = UBlueprintToolset::GetDefaultObject(Blueprint);
			TestEqual(TEXT("Matches CDO"), Cdo, Blueprint->GeneratedClass->GetDefaultObject());
		});

		It(TEXT("GetGraph finds the event graph by name"), [this]()
		{
			UBlueprint* Blueprint = CreateActorBlueprint();
			UEdGraph* Graph = UBlueprintToolset::GetGraph(Blueprint, TEXT("EventGraph"));
			TestNotNull(TEXT("Found"), Graph);
		});

		It(TEXT("GetGraph raises and lists available graphs for an unknown name"), [this]()
		{
			UBlueprint* Blueprint = CreateActorBlueprint();
			const FString Error = CaptureError([&]() { UBlueprintToolset::GetGraph(Blueprint, TEXT("NoSuchGraph")); });
			TestTrue(TEXT("Mentions available graphs"), Error.Contains(TEXT("Available graphs")));
			TestTrue(TEXT("Lists EventGraph"), Error.Contains(TEXT("EventGraph")));
		});

		It(TEXT("ListGraphs includes EventGraph and added function graphs"), [this]()
		{
			UBlueprint* Blueprint = CreateActorBlueprint();
			TArray<UEdGraph*> Graphs = UBlueprintToolset::ListGraphs(Blueprint);
			TestTrue(TEXT("Non-empty"), Graphs.Num() > 0);
			UBlueprintToolset::AddFunctionGraph(Blueprint, TEXT("MyFunction"), {});
			Graphs = UBlueprintToolset::ListGraphs(Blueprint);
			bool bFound = false;
			for (UEdGraph* G : Graphs) { bFound |= (G->GetName() == TEXT("MyFunction")); }
			TestTrue(TEXT("Found new graph"), bFound);
		});
	});

	Describe(TEXT("DiffGraphs"), [this]()
	{
		It(TEXT("reports no differences when a graph is compared with itself"), [this]()
		{
			UBlueprint* Blueprint = CreateActorBlueprint();
			UEdGraph* Graph = EventGraph(Blueprint);
			UBlueprintToolset::CreateNode(Graph, TEXT("KismetSystemLibrary.PrintString"), FIntPoint(200, 200));
			const FBlueprintGraphDiff Diff = UBlueprintToolset::DiffGraphs(Graph, Graph);
			TestEqual(TEXT("No differences"), Diff.Differences.Num(), 0);
			TestEqual(TEXT("Every node is matched"), Diff.NodeMatches.Num(), Graph->Nodes.Num());
		});

		It(TEXT("reports a node that exists only in the new graph as added"), [this]()
		{
			UEdGraph* OldGraph = UBlueprintToolset::AddFunctionGraph(CreateActorBlueprint(TEXT("Old")), TEXT("MyFunction"), {});
			UEdGraph* NewGraph = UBlueprintToolset::AddFunctionGraph(CreateActorBlueprint(TEXT("New")), TEXT("MyFunction"), {});
			UEdGraphNode* PrintNode = UBlueprintToolset::CreateNode(NewGraph, TEXT("KismetSystemLibrary.PrintString"), FIntPoint(200, 0));

			const FBlueprintGraphDiff Diff = UBlueprintToolset::DiffGraphs(OldGraph, NewGraph);
			const FBlueprintGraphDifference* Added = Diff.Differences.FindByPredicate([](const FBlueprintGraphDifference& Difference)
			{
				return Difference.Kind == EBlueprintGraphDifferenceKind::NodeAdded;
			});
			if (TestNotNull(TEXT("Added difference"), Added))
			{
				check(Added);
				TestEqual(TEXT("New node"), Added->NewNode.Get(), PrintNode);
				TestNull(TEXT("No old node"), Added->OldNode.Get());
			}
		});

		It(TEXT("reports a node that exists only in the old graph as removed"), [this]()
		{
			UEdGraph* OldGraph = UBlueprintToolset::AddFunctionGraph(CreateActorBlueprint(TEXT("Old")), TEXT("MyFunction"), {});
			UEdGraph* NewGraph = UBlueprintToolset::AddFunctionGraph(CreateActorBlueprint(TEXT("New")), TEXT("MyFunction"), {});
			UEdGraphNode* PrintNode = UBlueprintToolset::CreateNode(OldGraph, TEXT("KismetSystemLibrary.PrintString"), FIntPoint(200, 0));

			const FBlueprintGraphDiff Diff = UBlueprintToolset::DiffGraphs(OldGraph, NewGraph);
			const FBlueprintGraphDifference* Removed = Diff.Differences.FindByPredicate([](const FBlueprintGraphDifference& Difference)
			{
				return Difference.Kind == EBlueprintGraphDifferenceKind::NodeRemoved;
			});
			if (TestNotNull(TEXT("Removed difference"), Removed))
			{
				check(Removed);
				TestEqual(TEXT("Old node"), Removed->OldNode.Get(), PrintNode);
				TestNull(TEXT("No new node"), Removed->NewNode.Get());
			}
		});

		It(TEXT("raises when either graph is null"), [this]()
		{
			UEdGraph* Graph = EventGraph(CreateActorBlueprint());
			TestFalse(TEXT("Null old graph raises"), CaptureError([&]() { UBlueprintToolset::DiffGraphs(nullptr, Graph); }).IsEmpty());
			TestFalse(TEXT("Null new graph raises"), CaptureError([&]() { UBlueprintToolset::DiffGraphs(Graph, nullptr); }).IsEmpty());
		});
	});

	// -------------------------------------------------------------------------
	// Function graphs / events
	// -------------------------------------------------------------------------

	Describe(TEXT("AddFunctionGraph/AddEvent/RemoveFunctionGraph"), [this]()
	{
		It(TEXT("adds a new function graph"), [this]()
		{
			UBlueprint* Blueprint = CreateActorBlueprint();
			UEdGraph* Graph = UBlueprintToolset::AddFunctionGraph(Blueprint, TEXT("MyFunction"), {});
			TestNotNull(TEXT("Created"), Graph);
			TestNotNull(TEXT("Retrievable"), UBlueprintToolset::GetGraph(Blueprint, TEXT("MyFunction")));
		});

		It(TEXT("returns the existing graph on repeated calls"), [this]()
		{
			UBlueprint* Blueprint = CreateActorBlueprint();
			UEdGraph* First = UBlueprintToolset::AddFunctionGraph(Blueprint, TEXT("MyFunction"), {});
			UEdGraph* Second = UBlueprintToolset::AddFunctionGraph(Blueprint, TEXT("MyFunction"), {});
			TestEqual(TEXT("Same graph"), First, Second);
		});

		It(TEXT("rejects an inherited event-shape name"), [this]()
		{
			UBlueprint* Blueprint = CreateActorBlueprint();
			const FString Error = CaptureError([&]() { UBlueprintToolset::AddFunctionGraph(Blueprint, TEXT("ReceiveAnyDamage"), {}); });
			TestFalse(TEXT("Raises"), Error.IsEmpty());
		});

		It(TEXT("overrides an inherited overridable function, idempotently"), [this]()
		{
			UBlueprint* Blueprint = CreateActorBlueprint();
			FString Target;
			for (const FBlueprintFunctionInfo& F : UBlueprintToolset::ListFunctions(Blueprint))
			{
				if (!F.bIsImplemented) { Target = F.Name.ToString(); break; }
			}
			if (Target.IsEmpty()) { return; } // No overridable functions on this parent - nothing to test.
			UEdGraph* First = UBlueprintToolset::AddFunctionGraph(Blueprint, Target, {});
			TestNotNull(TEXT("Created override"), First);
			TestEqual(TEXT("Graph named after target"), First->GetName(), Target);
			UEdGraph* Second = UBlueprintToolset::AddFunctionGraph(Blueprint, Target, {});
			TestEqual(TEXT("Idempotent"), First, Second);
		});

		It(TEXT("AddEvent creates an override for an inherited event, idempotently"), [this]()
		{
			UBlueprint* Blueprint = CreateActorBlueprint();
			UEdGraphNode* First = UBlueprintToolset::AddEvent(Blueprint, TEXT("ReceiveAnyDamage"), {});
			TestTrue(TEXT("Is K2Node_Event"), First->IsA<UK2Node_Event>());
			TestFalse(TEXT("Not a custom event"), First->IsA<UK2Node_CustomEvent>());
			UEdGraphNode* Second = UBlueprintToolset::AddEvent(Blueprint, TEXT("ReceiveAnyDamage"), {});
			TestEqual(TEXT("Idempotent"), First, Second);
		});

		It(TEXT("AddEvent creates a custom event from Custom|Name, preserving reserved characters, idempotently"), [this]()
		{
			UBlueprint* Blueprint = CreateActorBlueprint();
			UEdGraphNode* Node = UBlueprintToolset::AddEvent(Blueprint, TEXT("Custom|Done%20Event"), {});
			if (!TestNotNull(TEXT("Created"), Node))
			{
				return;
			}
			TestTrue(TEXT("Is custom event"), Node->IsA<UK2Node_CustomEvent>());
			TestTrue(TEXT("Title contains exact name"), Node->GetNodeTitle(ENodeTitleType::FullTitle).ToString().Contains(TEXT("Done%20Event")));
			TestEqual(TEXT("Idempotent"), UBlueprintToolset::AddEvent(Blueprint, TEXT("Custom|Done%20Event"), {}), Node);
			TestEqual(TEXT("The bare name finds it too"), UBlueprintToolset::AddEvent(Blueprint, TEXT("Done%20Event"), {}), Node);
		});

		It(TEXT("AddEvent refuses a name that is neither an inherited nor an interface event"), [this]()
		{
			UBlueprint* Blueprint = CreateActorBlueprint();
			UEdGraph* Graph = EventGraph(Blueprint);
			const int32 NodesBefore = Graph->Nodes.Num();
			const FString Error = CaptureError([&]() { UBlueprintToolset::AddEvent(Blueprint, TEXT("NotAnInheritedEvent"), {}); });
			TestTrue(TEXT("Names the event"), Error.Contains(TEXT("NotAnInheritedEvent")));
			TestTrue(TEXT("Points at the custom-event spelling"), Error.Contains(TEXT("Custom|NotAnInheritedEvent")));
			TestTrue(TEXT("Lists an inherited event"), Error.Contains(TEXT("ReceiveAnyDamage")));
			TestEqual(TEXT("Creates nothing"), Graph->Nodes.Num(), NodesBefore);
		});

		It(TEXT("AddEvent takes an entry reference as read back from a node"), [this]()
		{
			UBlueprint* Blueprint = CreateActorBlueprint();
			UEdGraphNode* Node = UBlueprintToolset::AddEvent(Blueprint, TEXT("entry self.ReceiveAnyDamage"), FIntPoint(100, 200));
			if (!TestNotNull(TEXT("Created"), Node))
			{
				return;
			}
			TestTrue(TEXT("An override event"), Node->IsA<UK2Node_Event>() && !Node->IsA<UK2Node_CustomEvent>());
			TestEqual(TEXT("Reads back as the entry reference"), NodeInfo(Node).Reference, FString(TEXT("entry self.ReceiveAnyDamage")));
			TestEqual(TEXT("Placed where asked"), NodeInfo(Node).Position, FIntPoint(100, 200));
			TestEqual(TEXT("The bare name finds it"), UBlueprintToolset::AddEvent(Blueprint, TEXT("ReceiveAnyDamage"), {}), Node);
		});

		It(TEXT("AddEvent rejects an inherited function-shape name"), [this]()
		{
			UBlueprint* Blueprint = CreateActorBlueprint();
			FString Target;
			for (const FBlueprintFunctionInfo& F : UBlueprintToolset::ListFunctions(Blueprint))
			{
				if (!F.bIsImplemented) { Target = F.Name.ToString(); break; }
			}
			if (Target.IsEmpty()) { return; }
			const FString Error = CaptureError([&]() { UBlueprintToolset::AddEvent(Blueprint, Target, {}); });
			TestFalse(TEXT("Raises"), Error.IsEmpty());
		});

		It(TEXT("RemoveFunctionGraph removes a function graph"), [this]()
		{
			UBlueprint* Blueprint = CreateActorBlueprint();
			UBlueprintToolset::AddFunctionGraph(Blueprint, TEXT("MyFunction"), {});
			UBlueprintToolset::RemoveFunctionGraph(Blueprint, TEXT("MyFunction"));
			for (UEdGraph* G : UBlueprintToolset::ListGraphs(Blueprint))
			{
				TestNotEqual(TEXT("Removed"), G->GetName(), FString(TEXT("MyFunction")));
			}
		});

		It(TEXT("ListEvents surfaces inherited unimplemented events"), [this]()
		{
			UBlueprint* Blueprint = CreateActorBlueprint();
			bool bFound = false, bImplemented = true;
			for (const FBlueprintFunctionInfo& E : UBlueprintToolset::ListEvents(Blueprint))
			{
				if (E.Name.ToString() == TEXT("ReceiveAnyDamage")) { bFound = true; bImplemented = E.bIsImplemented; }
			}
			TestTrue(TEXT("Found"), bFound);
			TestFalse(TEXT("Not implemented yet"), bImplemented);
		});

		It(TEXT("ListFunctions returns FBlueprintFunctionInfo entries"), [this]()
		{
			UBlueprint* Blueprint = CreateActorBlueprint();
			TestTrue(TEXT("Non-empty"), UBlueprintToolset::ListFunctions(Blueprint).Num() > 0);
		});
	});

	// -------------------------------------------------------------------------
	// Function / dispatcher params
	// -------------------------------------------------------------------------

	Describe(TEXT("AddFunctionParam/RemoveFunctionParam"), [this]()
	{
		It(TEXT("adds an input and output param, settable and queryable"), [this]()
		{
			UBlueprint* Blueprint = CreateActorBlueprint();
			UEdGraph* Graph = UBlueprintToolset::AddFunctionGraph(Blueprint, TEXT("MyFunction"), {});
			FBlueprintPinID InPin = UBlueprintToolset::AddFunctionParam(Graph, TEXT("MyInput"), TEXT("float"), true, {});
			UBlueprintToolset::SetPinValue(InPin, TEXT("1.0"));
			TArray<UEdGraphNode*> Nodes = UBlueprintToolset::FindNodes(Graph);
			FBlueprintNodeInfo Info0 = NodeInfo(Nodes[0]);
			FBlueprintPinInfo MyInput = FindPin(Info0, TEXT("MyInput"), false);
			TestEqual(TEXT("Value set"), MyInput.Value, FString(TEXT("1.0")));
			FBlueprintPinID OutPin = UBlueprintToolset::AddFunctionParam(Graph, TEXT("MyOutput"), TEXT("float"), false, {});
			Nodes = UBlueprintToolset::FindNodes(Graph);
			FBlueprintNodeInfo Info1 = NodeInfo(Nodes[1]);
			TestFalse(TEXT("Output pin present"), FindPin(Info1, TEXT("MyOutput"), true).Name.IsEmpty());
		});

		It(TEXT("removes an input and output param"), [this]()
		{
			UBlueprint* Blueprint = CreateActorBlueprint();
			UEdGraph* Graph = UBlueprintToolset::AddFunctionGraph(Blueprint, TEXT("MyFunction"), {});
			UBlueprintToolset::AddFunctionParam(Graph, TEXT("MyInput"), TEXT("float"), true, {});
			UBlueprintToolset::RemoveFunctionParam(Graph, TEXT("MyInput"), true);
			FBlueprintNodeInfo Info0 = NodeInfo(UBlueprintToolset::FindNodes(Graph)[0]);
			TestTrue(TEXT("Input pin gone"), FindPin(Info0, TEXT("MyInput"), false).Name.IsEmpty());

			UBlueprintToolset::AddFunctionParam(Graph, TEXT("MyOutput"), TEXT("float"), false, {});
			UBlueprintToolset::RemoveFunctionParam(Graph, TEXT("MyOutput"), false);
			FBlueprintNodeInfo Info1 = NodeInfo(UBlueprintToolset::FindNodes(Graph)[1]);
			TestTrue(TEXT("Output pin gone"), FindPin(Info1, TEXT("MyOutput"), true).Name.IsEmpty());
		});

		It(TEXT("removing a missing param raises"), [this]()
		{
			UBlueprint* Blueprint = CreateActorBlueprint();
			UEdGraph* Graph = UBlueprintToolset::AddFunctionGraph(Blueprint, TEXT("MyFunction"), {});
			const FString Error = CaptureError([&]() { UBlueprintToolset::RemoveFunctionParam(Graph, TEXT("DoesNotExist"), true); });
			TestFalse(TEXT("Raises"), Error.IsEmpty());
		});

		It(TEXT("raises when the engine renames a new output pin to avoid colliding with a compiled input of the same name"), [this]()
		{
			UBlueprint* Blueprint = CreateActorBlueprint();
			UEdGraph* Graph = UBlueprintToolset::AddFunctionGraph(Blueprint, TEXT("MyFunction"), {});
			UBlueprintToolset::AddFunctionParam(Graph, TEXT("X"), TEXT("float"), true, {});
			UBlueprintToolset::CompileBlueprint(Blueprint, false);

			const FString Error = CaptureError([&]()
			{
				UBlueprintToolset::AddFunctionParam(Graph, TEXT("X"), TEXT("float"), false, {});
			});
			TestTrue(TEXT("Raises when the added pin can't be found by its original name"),
				Error.Contains(TEXT("could not find a pin")));
		});

		It(TEXT("adds struct input and output params"), [this]()
		{
			UBlueprint* Blueprint = CreateActorBlueprint();
			UEdGraph* Graph = UBlueprintToolset::AddFunctionGraph(Blueprint, TEXT("MyFunction"), {});
			UBlueprintToolset::AddStructFunctionParam(Graph, TEXT("MyHitInput"), TBaseStructure<FHitResult>::Get(), true, {});
			FBlueprintNodeInfo Info0 = NodeInfo(UBlueprintToolset::FindNodes(Graph)[0]);
			TestFalse(TEXT("Output pin present"), FindPin(Info0, TEXT("MyHitInput"), false).Name.IsEmpty());
			UBlueprintToolset::AddStructFunctionParam(Graph, TEXT("MyHitOutput"), TBaseStructure<FHitResult>::Get(), false, {});
			FBlueprintNodeInfo Info1 = NodeInfo(UBlueprintToolset::FindNodes(Graph)[1]);
			TestFalse(TEXT("Input pin present"), FindPin(Info1, TEXT("MyHitOutput"), true).Name.IsEmpty());
		});

		It(TEXT("adds object reference input and output params"), [this]()
		{
			UBlueprint* Blueprint = CreateActorBlueprint();
			UEdGraph* Graph = UBlueprintToolset::AddFunctionGraph(Blueprint, TEXT("MyFunction"), {});
			UBlueprintToolset::AddObjectFunctionParam(Graph, TEXT("MyActorInput"), AActor::StaticClass(), true, {});
			FBlueprintNodeInfo Info0 = NodeInfo(UBlueprintToolset::FindNodes(Graph)[0]);
			const FBlueprintPinInfo In = FindPin(Info0, TEXT("MyActorInput"), false);
			TestEqual(TEXT("Type id"), In.TypeId, FString(TEXT("Actor Object Reference")));
			UBlueprintToolset::AddObjectFunctionParam(Graph, TEXT("MyActorOutput"), AActor::StaticClass(), false, {});
			FBlueprintNodeInfo Info1 = NodeInfo(UBlueprintToolset::FindNodes(Graph)[1]);
			const FBlueprintPinInfo Out = FindPin(Info1, TEXT("MyActorOutput"), true);
			TestEqual(TEXT("Type id"), Out.TypeId, FString(TEXT("Actor Object Reference")));
		});

		It(TEXT("re-adding a param with the same name and type is idempotent (plain, struct, object)"), [this]()
		{
			UBlueprint* Blueprint = CreateActorBlueprint();
			UEdGraph* Graph = UBlueprintToolset::AddFunctionGraph(Blueprint, TEXT("MyFunction"), {});
			FBlueprintPinID First = UBlueprintToolset::AddFunctionParam(Graph, TEXT("MyInput"), TEXT("float"), true, {});
			FBlueprintPinID Again = UBlueprintToolset::AddFunctionParam(Graph, TEXT("MyInput"), TEXT("float"), true, {});
			TestEqual(TEXT("Same pin index"), Again.IndexId, First.IndexId);

			UEdGraph* Graph2 = UBlueprintToolset::AddFunctionGraph(Blueprint, TEXT("MyFunction2"), {});
			FBlueprintPinID FirstS = UBlueprintToolset::AddStructFunctionParam(Graph2, TEXT("MyHit"), TBaseStructure<FHitResult>::Get(), true, {});
			FBlueprintPinID AgainS = UBlueprintToolset::AddStructFunctionParam(Graph2, TEXT("MyHit"), TBaseStructure<FHitResult>::Get(), true, {});
			TestEqual(TEXT("Same struct pin index"), AgainS.IndexId, FirstS.IndexId);

			UEdGraph* Graph3 = UBlueprintToolset::AddFunctionGraph(Blueprint, TEXT("MyFunction3"), {});
			FBlueprintPinID FirstO = UBlueprintToolset::AddObjectFunctionParam(Graph3, TEXT("MyActor"), AActor::StaticClass(), true, {});
			FBlueprintPinID AgainO = UBlueprintToolset::AddObjectFunctionParam(Graph3, TEXT("MyActor"), AActor::StaticClass(), true, {});
			TestEqual(TEXT("Same object pin index"), AgainO.IndexId, FirstO.IndexId);
		});

		It(TEXT("name conflict with a different type raises, naming both types"), [this]()
		{
			UBlueprint* Blueprint = CreateActorBlueprint();
			UEdGraph* Graph = UBlueprintToolset::AddFunctionGraph(Blueprint, TEXT("MyFunction"), {});
			UBlueprintToolset::AddFunctionParam(Graph, TEXT("MyInput"), TEXT("float"), true, {});
			const FString Error = CaptureError([&]() { UBlueprintToolset::AddFunctionParam(Graph, TEXT("MyInput"), TEXT("int"), true, {}); });
			TestTrue(TEXT("Names param"), Error.Contains(TEXT("MyInput")));
			TestTrue(TEXT("Names existing type"), Error.Contains(TEXT("already exists as")));
		});

		It(TEXT("passing-mode change on an existing param raises"), [this]()
		{
			UBlueprint* Blueprint = CreateActorBlueprint();
			UEdGraph* Graph = UBlueprintToolset::AddFunctionGraph(Blueprint, TEXT("Handler"), {});
			UBlueprintToolset::AddFunctionParam(Graph, TEXT("Value"), TEXT("string"), true, {});
			FBlueprintFunctionParamOptions Options;
			Options.bPassByReference = true;
			Options.bIsConst = true;
			const FString Error = CaptureError([&]() { UBlueprintToolset::AddFunctionParam(Graph, TEXT("Value"), TEXT("string"), true, Options); });
			TestFalse(TEXT("Raises"), Error.IsEmpty());
		});

		It(TEXT("is_const without pass_by_reference raises"), [this]()
		{
			UBlueprint* Blueprint = CreateActorBlueprint();
			UEdGraph* Graph = UBlueprintToolset::AddFunctionGraph(Blueprint, TEXT("Handler"), {});
			FBlueprintFunctionParamOptions Options;
			Options.bIsConst = true;
			const FString Error = CaptureError([&]() { UBlueprintToolset::AddFunctionParam(Graph, TEXT("Value"), TEXT("string"), true, Options); });
			TestFalse(TEXT("Raises"), Error.IsEmpty());
		});

		It(TEXT("pass_by_reference on an output param raises"), [this]()
		{
			UBlueprint* Blueprint = CreateActorBlueprint();
			UEdGraph* Graph = UBlueprintToolset::AddFunctionGraph(Blueprint, TEXT("Handler"), {});
			FBlueprintFunctionParamOptions Options;
			Options.bPassByReference = true;
			Options.bIsConst = true;
			const FString Error = CaptureError([&]() { UBlueprintToolset::AddFunctionParam(Graph, TEXT("Value"), TEXT("string"), false, Options); });
			TestFalse(TEXT("Raises"), Error.IsEmpty());
		});

		It(TEXT("pass_by_reference on a dispatcher param raises"), [this]()
		{
			UBlueprint* Blueprint = CreateActorBlueprint();
			UEdGraph* SigGraph = UBlueprintToolset::AddEventDispatcher(Blueprint, TEXT("OnDamaged"));
			FBlueprintFunctionParamOptions Options;
			Options.bPassByReference = true;
			Options.bIsConst = true;
			const FString Error = CaptureError([&]() { UBlueprintToolset::AddFunctionParam(SigGraph, TEXT("Value"), TEXT("string"), true, Options); });
			TestFalse(TEXT("Raises"), Error.IsEmpty());
		});

		It(TEXT("array/set/map container params"), [this]()
		{
			UBlueprint* Blueprint = CreateActorBlueprint();
			UEdGraph* Graph = UBlueprintToolset::AddFunctionGraph(Blueprint, TEXT("MyFunction"), {});
			FBlueprintFunctionParamOptions ArrayOpt; ArrayOpt.ContainerType = EBlueprintContainerType::Array;
			UBlueprintToolset::AddFunctionParam(Graph, TEXT("MyIntArray"), TEXT("int"), true, ArrayOpt);
			FBlueprintNodeInfo Info = NodeInfo(UBlueprintToolset::FindNodes(Graph)[0]);
			TestTrue(TEXT("Array type"), FindPin(Info, TEXT("MyIntArray"), false).TypeId.Contains(TEXT("Array")));

			UEdGraph* Graph2 = UBlueprintToolset::AddFunctionGraph(Blueprint, TEXT("MyFunction2"), {});
			FBlueprintFunctionParamOptions SetOpt; SetOpt.ContainerType = EBlueprintContainerType::Set;
			UBlueprintToolset::AddFunctionParam(Graph2, TEXT("MyIntSet"), TEXT("int"), true, SetOpt);
			FBlueprintNodeInfo Info2 = NodeInfo(UBlueprintToolset::FindNodes(Graph2)[0]);
			TestTrue(TEXT("Set type"), FindPin(Info2, TEXT("MyIntSet"), false).TypeId.Contains(TEXT("Set")));

			UEdGraph* Graph3 = UBlueprintToolset::AddFunctionGraph(Blueprint, TEXT("MyFunction3"), {});
			FBlueprintFunctionParamOptions MapOpt; MapOpt.ContainerType = EBlueprintContainerType::Map;
			UBlueprintToolset::AddFunctionParam(Graph3, TEXT("MyIntMap"), TEXT("int"), true, MapOpt);
			FBlueprintNodeInfo Info3 = NodeInfo(UBlueprintToolset::FindNodes(Graph3)[0]);
			TestTrue(TEXT("Map type"), FindPin(Info3, TEXT("MyIntMap"), false).TypeId.Contains(TEXT("Map")));

			UEdGraph* Graph4 = UBlueprintToolset::AddFunctionGraph(Blueprint, TEXT("MyFunction4"), {});
			UBlueprintToolset::AddStructFunctionParam(Graph4, TEXT("MyHitArray"), TBaseStructure<FHitResult>::Get(), true, ArrayOpt);
			FBlueprintNodeInfo Info4 = NodeInfo(UBlueprintToolset::FindNodes(Graph4)[0]);
			TestTrue(TEXT("Struct array type"), FindPin(Info4, TEXT("MyHitArray"), false).TypeId.Contains(TEXT("Array")));

			UEdGraph* Graph5 = UBlueprintToolset::AddFunctionGraph(Blueprint, TEXT("MyFunction5"), {});
			UBlueprintToolset::AddObjectFunctionParam(Graph5, TEXT("MyActorArray"), AActor::StaticClass(), true, ArrayOpt);
			FBlueprintNodeInfo Info5 = NodeInfo(UBlueprintToolset::FindNodes(Graph5)[0]);
			TestTrue(TEXT("Object array type"), FindPin(Info5, TEXT("MyActorArray"), false).TypeId.Contains(TEXT("Array")));
		});
	});

	Describe(TEXT("Event dispatcher params via the graph API"), [this]()
	{
		It(TEXT("adds, lists, idempotently re-adds, and removes dispatcher params; rejects output params"), [this]()
		{
			UBlueprint* Blueprint = CreateActorBlueprint();
			UEdGraph* SigGraph = UBlueprintToolset::AddEventDispatcher(Blueprint, TEXT("OnDamaged"));
			UBlueprintToolset::AddFunctionParam(SigGraph, TEXT("Amount"), TEXT("int"), true, {});
			UBlueprintToolset::AddFunctionParam(SigGraph, TEXT("Location"), TEXT("Vector"), true, {});
			UBlueprintToolset::AddStructFunctionParam(SigGraph, TEXT("Hit"), TBaseStructure<FHitResult>::Get(), true, {});
			UBlueprintToolset::AddObjectFunctionParam(SigGraph, TEXT("Target"), AActor::StaticClass(), true, {});
			TArray<UEdGraphNode*> Nodes = UBlueprintToolset::FindNodes(SigGraph);
			FBlueprintNodeInfo Info = NodeInfo(Nodes[0]);
			for (const TCHAR* Name : {TEXT("Amount"), TEXT("Location"), TEXT("Hit"), TEXT("Target")})
			{
				TestFalse(FString::Printf(TEXT("Has %s"), Name), FindPin(Info, Name, false).Name.IsEmpty());
			}
			// Idempotent re-add.
			UBlueprintToolset::AddFunctionParam(SigGraph, TEXT("Amount"), TEXT("int"), true, {});
			// Conflicting type raises.
			FString Error = CaptureError([&]() { UBlueprintToolset::AddFunctionParam(SigGraph, TEXT("Amount"), TEXT("float"), true, {}); });
			TestFalse(TEXT("Conflict raises"), Error.IsEmpty());
			// Output param rejected.
			Error = CaptureError([&]() { UBlueprintToolset::AddFunctionParam(SigGraph, TEXT("Out"), TEXT("int"), false, {}); });
			TestFalse(TEXT("Output rejected"), Error.IsEmpty());
			// Remove.
			UBlueprintToolset::RemoveFunctionParam(SigGraph, TEXT("Amount"), true);
			Nodes = UBlueprintToolset::FindNodes(SigGraph);
			Info = NodeInfo(Nodes[0]);
			TestTrue(TEXT("Amount removed"), FindPin(Info, TEXT("Amount"), false).Name.IsEmpty());
			Error = CaptureError([&]() { UBlueprintToolset::RemoveFunctionParam(SigGraph, TEXT("Amount"), true); });
			TestFalse(TEXT("Re-remove raises"), Error.IsEmpty());
		});

		It(TEXT("dispatcher event node creates via create_node and appears in find_node_types"), [this]()
		{
			UBlueprint* Blueprint = CreateActorBlueprint();
			UEdGraph* SigGraph = UBlueprintToolset::AddEventDispatcher(Blueprint, TEXT("OnDamaged"));
			UBlueprintToolset::AddFunctionParam(SigGraph, TEXT("Amount"), TEXT("int"), true, {});
			UEdGraph* EvtGraph = EventGraph(Blueprint);
			UEdGraphNode* Node = UBlueprintToolset::CreateNodeByPaletteId(EvtGraph, TEXT("Default|EventDispatcherOnDamaged"), FIntPoint::ZeroValue);
			TestNotNull(TEXT("Created"), Node);
			const FString Error = CaptureError([&]() { UBlueprintToolset::CreateNodeByPaletteId(EvtGraph, TEXT("Default|EventDispatcherNoSuch"), FIntPoint::ZeroValue); });
			TestFalse(TEXT("Unknown dispatcher raises"), Error.IsEmpty());
			TestTrue(TEXT("Appears in find_node_types"),
				UBlueprintToolset::FindNodeTypes(EvtGraph, TEXT("EventDispatcher"), {}).Contains(TEXT("Default|EventDispatcherOnDamaged")));
		});

		It(TEXT("event dispatchers add/list/remove; remove_function_graph works for them"), [this]()
		{
			UBlueprint* Blueprint = CreateActorBlueprint();
			TestEqual(TEXT("None initially"), UBlueprintToolset::ListEventDispatchers(Blueprint).Num(), 0);
			UEdGraph* Sig = UBlueprintToolset::AddEventDispatcher(Blueprint, TEXT("OnDamaged"));
			TestEqual(TEXT("Named OnDamaged"), Sig->GetName(), FString(TEXT("OnDamaged")));
			UBlueprintToolset::AddEventDispatcher(Blueprint, TEXT("OnHealed"));
			TArray<FString> Names;
			for (UEdGraph* G : UBlueprintToolset::ListEventDispatchers(Blueprint)) { Names.Add(G->GetName()); }
			TestTrue(TEXT("Has OnDamaged"), Names.Contains(TEXT("OnDamaged")));
			TestTrue(TEXT("Has OnHealed"), Names.Contains(TEXT("OnHealed")));
			FString Error = CaptureError([&]() { UBlueprintToolset::AddEventDispatcher(Blueprint, TEXT("OnDamaged")); });
			TestFalse(TEXT("Duplicate add raises"), Error.IsEmpty());
			UBlueprintToolset::RemoveFunctionGraph(Blueprint, TEXT("OnDamaged"));
			Names.Reset();
			for (UEdGraph* G : UBlueprintToolset::ListEventDispatchers(Blueprint)) { Names.Add(G->GetName()); }
			TestFalse(TEXT("Removed"), Names.Contains(TEXT("OnDamaged")));
			Error = CaptureError([&]() { UBlueprintToolset::RemoveFunctionGraph(Blueprint, TEXT("OnDamaged")); });
			TestFalse(TEXT("Re-remove raises"), Error.IsEmpty());
		});
	});

	// -------------------------------------------------------------------------
	// Function flags
	// -------------------------------------------------------------------------

	Describe(TEXT("GetFunctionFlags/SetFunctionFlags"), [this]()
	{
		It(TEXT("defaults are public, non-pure, with empty text fields"), [this]()
		{
			UBlueprint* Blueprint = CreateActorBlueprint();
			UEdGraph* Graph = UBlueprintToolset::AddFunctionGraph(Blueprint, TEXT("MyFunc"), {});
			FBlueprintFunctionFlags Flags = UBlueprintToolset::GetFunctionFlags(Graph);
			TestEqual(TEXT("Public"), Flags.Access.Get(EBlueprintFunctionAccessSpecifier::Private), EBlueprintFunctionAccessSpecifier::Public);
			TestFalse(TEXT("Not pure"), Flags.bIsPure.Get(true));
			TestFalse(TEXT("Not const"), Flags.bIsConst.Get(true));
			TestEqual(TEXT("Empty category"), Flags.Category.Get(TEXT("x")), FString());
			TestEqual(TEXT("Empty tooltip"), Flags.Tooltip.Get(TEXT("x")), FString());
		});

		It(TEXT("every flag round-trips through set/get, one at a time"), [this]()
		{
			UBlueprint* Blueprint = CreateActorBlueprint();
			auto Check = [this, Blueprint](const FString& Name, TFunction<void(FBlueprintFunctionFlags&)> Set, TFunction<bool(const FBlueprintFunctionFlags&)> Verify)
			{
				UEdGraph* Graph = UBlueprintToolset::AddFunctionGraph(Blueprint, TEXT("Func_") + Name, {});
				FBlueprintFunctionFlags Flags;
				Set(Flags);
				UBlueprintToolset::SetFunctionFlags(Graph, Flags);
				UBlueprintToolset::CompileBlueprint(Blueprint, false);
				TestTrue(FString::Printf(TEXT("flag \"%s\" round-trips"), *Name), Verify(UBlueprintToolset::GetFunctionFlags(Graph)));
			};
			Check(TEXT("private"), [](FBlueprintFunctionFlags& F) { F.Access = EBlueprintFunctionAccessSpecifier::Private; },
				[](const FBlueprintFunctionFlags& F) { return F.Access == EBlueprintFunctionAccessSpecifier::Private; });
			Check(TEXT("protected"), [](FBlueprintFunctionFlags& F) { F.Access = EBlueprintFunctionAccessSpecifier::Protected; },
				[](const FBlueprintFunctionFlags& F) { return F.Access == EBlueprintFunctionAccessSpecifier::Protected; });
			Check(TEXT("pure"), [](FBlueprintFunctionFlags& F) { F.bIsPure = true; }, [](const FBlueprintFunctionFlags& F) { return F.bIsPure.Get(false); });
			Check(TEXT("const"), [](FBlueprintFunctionFlags& F) { F.bIsConst = true; }, [](const FBlueprintFunctionFlags& F) { return F.bIsConst.Get(false); });
			Check(TEXT("exec"), [](FBlueprintFunctionFlags& F) { F.bIsExec = true; }, [](const FBlueprintFunctionFlags& F) { return F.bIsExec.Get(false); });
			Check(TEXT("threadsafe"), [](FBlueprintFunctionFlags& F) { F.bIsThreadSafe = true; }, [](const FBlueprintFunctionFlags& F) { return F.bIsThreadSafe.Get(false); });
			Check(TEXT("callineditor"), [](FBlueprintFunctionFlags& F) { F.bIsCallInEditor = true; }, [](const FBlueprintFunctionFlags& F) { return F.bIsCallInEditor.Get(false); });
			Check(TEXT("unsafeconstruction"), [](FBlueprintFunctionFlags& F) { F.bIsUnsafeDuringActorConstruction = true; }, [](const FBlueprintFunctionFlags& F) { return F.bIsUnsafeDuringActorConstruction.Get(false); });
			Check(TEXT("deprecated"), [](FBlueprintFunctionFlags& F) { F.bIsDeprecated = true; }, [](const FBlueprintFunctionFlags& F) { return F.bIsDeprecated.Get(false); });
			Check(TEXT("category"), [](FBlueprintFunctionFlags& F) { F.Category = FString(TEXT("Corgi")); }, [](const FBlueprintFunctionFlags& F) { return F.Category.Get(FString()) == TEXT("Corgi"); });
			Check(TEXT("tooltip"), [](FBlueprintFunctionFlags& F) { F.Tooltip = FString(TEXT("Refreshes the contract row.")); }, [](const FBlueprintFunctionFlags& F) { return F.Tooltip.Get(FString()) == TEXT("Refreshes the contract row."); });
			Check(TEXT("keywords"), [](FBlueprintFunctionFlags& F) { F.Keywords = FString(TEXT("contract refresh")); }, [](const FBlueprintFunctionFlags& F) { return F.Keywords.Get(FString()) == TEXT("contract refresh"); });
			Check(TEXT("compacttitle"), [](FBlueprintFunctionFlags& F) { F.CompactNodeTitle = FString(TEXT("Refresh")); }, [](const FBlueprintFunctionFlags& F) { return F.CompactNodeTitle.Get(FString()) == TEXT("Refresh"); });
		});

		It(TEXT("a bool flag can be explicitly turned back off"), [this]()
		{
			UBlueprint* Blueprint = CreateActorBlueprint();
			UEdGraph* Graph = UBlueprintToolset::AddFunctionGraph(Blueprint, TEXT("MyFunc"), {});
			FBlueprintFunctionFlags On; On.bIsPure = true;
			UBlueprintToolset::SetFunctionFlags(Graph, On);
			UBlueprintToolset::CompileBlueprint(Blueprint, false);
			TestTrue(TEXT("On"), UBlueprintToolset::GetFunctionFlags(Graph).bIsPure.Get(false));
			FBlueprintFunctionFlags Off; Off.bIsPure = false;
			UBlueprintToolset::SetFunctionFlags(Graph, Off);
			UBlueprintToolset::CompileBlueprint(Blueprint, false);
			TestFalse(TEXT("Off"), UBlueprintToolset::GetFunctionFlags(Graph).bIsPure.Get(true));
		});

		It(TEXT("deprecation message round-trips alongside is_deprecated"), [this]()
		{
			UBlueprint* Blueprint = CreateActorBlueprint();
			UEdGraph* Graph = UBlueprintToolset::AddFunctionGraph(Blueprint, TEXT("MyFunc"), {});
			FBlueprintFunctionFlags Flags;
			Flags.bIsDeprecated = true;
			Flags.DeprecationMessage = FString(TEXT("Use MyNewFunc instead."));
			UBlueprintToolset::SetFunctionFlags(Graph, Flags);
			UBlueprintToolset::CompileBlueprint(Blueprint, false);
			FBlueprintFunctionFlags Result = UBlueprintToolset::GetFunctionFlags(Graph);
			TestTrue(TEXT("Deprecated"), Result.bIsDeprecated.Get(false));
			TestEqual(TEXT("Message"), Result.DeprecationMessage.Get(FString()), FString(TEXT("Use MyNewFunc instead.")));
		});

		It(TEXT("partial sets preserve previously-set fields (flags and text)"), [this]()
		{
			UBlueprint* Blueprint = CreateActorBlueprint();
			UEdGraph* Graph = UBlueprintToolset::AddFunctionGraph(Blueprint, TEXT("MyFunc"), {});
			FBlueprintFunctionFlags Flags;
			Flags.bIsPure = true;
			Flags.Access = EBlueprintFunctionAccessSpecifier::Private;
			Flags.Category = FString(TEXT("Corgi"));
			Flags.Tooltip = FString(TEXT("Refreshes the contract row."));
			UBlueprintToolset::SetFunctionFlags(Graph, Flags);
			UBlueprintToolset::CompileBlueprint(Blueprint, false);
			FBlueprintFunctionFlags ConstOnly; ConstOnly.bIsConst = true;
			UBlueprintToolset::SetFunctionFlags(Graph, ConstOnly);
			UBlueprintToolset::CompileBlueprint(Blueprint, false);
			FBlueprintFunctionFlags Result = UBlueprintToolset::GetFunctionFlags(Graph);
			TestTrue(TEXT("Const set"), Result.bIsConst.Get(false));
			TestTrue(TEXT("Pure preserved"), Result.bIsPure.Get(false));
			TestEqual(TEXT("Access preserved"), Result.Access.Get(EBlueprintFunctionAccessSpecifier::Public), EBlueprintFunctionAccessSpecifier::Private);
			TestEqual(TEXT("Category preserved"), Result.Category.Get(FString()), FString(TEXT("Corgi")));
			TestEqual(TEXT("Tooltip preserved"), Result.Tooltip.Get(FString()), FString(TEXT("Refreshes the contract row.")));
		});

		It(TEXT("empty strings clear category and text fields"), [this]()
		{
			UBlueprint* Blueprint = CreateActorBlueprint();
			UEdGraph* Graph = UBlueprintToolset::AddFunctionGraph(Blueprint, TEXT("MyFunc"), {});
			FBlueprintFunctionFlags Populated;
			Populated.Category = FString(TEXT("Corgi"));
			Populated.Tooltip = FString(TEXT("t"));
			Populated.Keywords = FString(TEXT("k"));
			Populated.CompactNodeTitle = FString(TEXT("c"));
			UBlueprintToolset::SetFunctionFlags(Graph, Populated);
			UBlueprintToolset::CompileBlueprint(Blueprint, false);
			FBlueprintFunctionFlags Cleared;
			Cleared.Category = FString();
			Cleared.Tooltip = FString();
			Cleared.Keywords = FString();
			Cleared.CompactNodeTitle = FString();
			UBlueprintToolset::SetFunctionFlags(Graph, Cleared);
			UBlueprintToolset::CompileBlueprint(Blueprint, false);
			FBlueprintFunctionFlags Result = UBlueprintToolset::GetFunctionFlags(Graph);
			TestEqual(TEXT("Category cleared"), Result.Category.Get(TEXT("x")), FString());
			TestEqual(TEXT("Tooltip cleared"), Result.Tooltip.Get(TEXT("x")), FString());
			TestEqual(TEXT("Keywords cleared"), Result.Keywords.Get(TEXT("x")), FString());
			TestEqual(TEXT("CompactTitle cleared"), Result.CompactNodeTitle.Get(TEXT("x")), FString());
		});

		It(TEXT("a pure function's call node has no execution pins"), [this]()
		{
			UBlueprint* Blueprint = CreateActorBlueprint();
			UEdGraph* Graph = UBlueprintToolset::AddFunctionGraph(Blueprint, TEXT("MyPureFunc"), {});
			UBlueprintToolset::AddFunctionParam(Graph, TEXT("Result"), TEXT("int"), false, {});
			FBlueprintFunctionFlags Flags; Flags.bIsPure = true;
			UBlueprintToolset::SetFunctionFlags(Graph, Flags);
			UBlueprintToolset::CompileBlueprint(Blueprint, false);
			UEdGraph* EvtGraph = EventGraph(Blueprint);
			UEdGraphNode* CallNode = UBlueprintToolset::CreateNode(EvtGraph, TEXT("self.MyPureFunc"), FIntPoint::ZeroValue);
			FBlueprintNodeInfo Info = NodeInfo(CallNode);
			TestTrue(TEXT("No execute pin"), FindPin(Info, TEXT("execute"), true).Name.IsEmpty());
			TestTrue(TEXT("No then pin"), FindPin(Info, TEXT("then"), false).Name.IsEmpty());
			TestFalse(TEXT("Has Result"), FindPin(Info, TEXT("Result"), false).Name.IsEmpty());
		});

		It(TEXT("AddFunctionGraph applies flags to the new function"), [this]()
		{
			UBlueprint* Blueprint = CreateActorBlueprint();
			FBlueprintFunctionFlags Flags;
			Flags.bIsPure = true;
			Flags.Access = EBlueprintFunctionAccessSpecifier::Private;
			UEdGraph* Graph = UBlueprintToolset::AddFunctionGraph(Blueprint, TEXT("MyPureFunc"), Flags);
			UBlueprintToolset::CompileBlueprint(Blueprint, false);
			FBlueprintFunctionFlags Result = UBlueprintToolset::GetFunctionFlags(Graph);
			TestTrue(TEXT("Pure"), Result.bIsPure.Get(false));
			TestEqual(TEXT("Private"), Result.Access.Get(EBlueprintFunctionAccessSpecifier::Public), EBlueprintFunctionAccessSpecifier::Private);
		});

		It(TEXT("rejects the event graph and dispatcher graphs"), [this]()
		{
			UBlueprint* Blueprint = CreateActorBlueprint();
			UEdGraph* EvtGraph = EventGraph(Blueprint);
			FString Error = CaptureError([&]() { UBlueprintToolset::GetFunctionFlags(EvtGraph); });
			TestFalse(TEXT("Event graph raises"), Error.IsEmpty());
			UEdGraph* SigGraph = UBlueprintToolset::AddEventDispatcher(Blueprint, TEXT("OnDamaged"));
			FBlueprintFunctionFlags Flags; Flags.bIsPure = true;
			Error = CaptureError([&]() { UBlueprintToolset::SetFunctionFlags(SigGraph, Flags); });
			TestFalse(TEXT("Dispatcher raises"), Error.IsEmpty());
		});
	});

	// -------------------------------------------------------------------------
	// Node references
	// -------------------------------------------------------------------------

	Describe(TEXT("CreateNode and GetNodeTypePins take references"), [this]()
	{
		It(TEXT("CreateNode creates the node a reference names, and GetNodeInfos reads the reference back"), [this]()
		{
			UBlueprint* Blueprint = CreateActorBlueprint();
			UEdGraph* Graph = EventGraph(Blueprint);
			UEdGraphNode* Node = UBlueprintToolset::CreateNode(Graph, TEXT("KismetSystemLibrary.PrintString"), FIntPoint(1, 2));
			if (!TestNotNull(TEXT("Created"), Node))
			{
				return;
			}
			TestTrue(TEXT("A function call"), Node->IsA<UK2Node_CallFunction>());
			const FBlueprintNodeInfo Info = NodeInfo(Node);
			TestEqual(TEXT("Reference"), Info.Reference, FString(TEXT("KismetSystemLibrary.PrintString")));
			TestEqual(TEXT("No anchor name"), Info.AnchorName, FString());
			TestEqual(TEXT("Position"), Info.Position, FIntPoint(1, 2));
		});

		It(TEXT("CreateNode refuses a palette id, listing the matching references, and creates nothing"), [this]()
		{
			UBlueprint* Blueprint = CreateActorBlueprint();
			UEdGraph* Graph = EventGraph(Blueprint);
			const int32 NodesBefore = Graph->Nodes.Num();
			const FString Error = CaptureError([&]() { UBlueprintToolset::CreateNode(Graph, TEXT("Development|PrintString"), FIntPoint::ZeroValue); });
			TestTrue(TEXT("Refuses palette ids"), Error.Contains(TEXT("Palette type ids are not accepted")));
			TestTrue(TEXT("Lists the matching reference"), Error.Contains(TEXT("KismetSystemLibrary.PrintString")));
			TestEqual(TEXT("Creates nothing"), Graph->Nodes.Num(), NodesBefore);
			const FString Padded = CaptureError([&]() { UBlueprintToolset::CreateNode(Graph, TEXT("  Development|PrintString  "), FIntPoint::ZeroValue); });
			TestTrue(TEXT("Surrounding spaces still get the matching references"), Padded.Contains(TEXT("KismetSystemLibrary.PrintString")));
		});

		It(TEXT("CreateNode refuses a palette id that matches nothing, pointing at FindNodeReferences"), [this]()
		{
			UEdGraph* Graph = EventGraph(CreateActorBlueprint());
			const FString Error = CaptureError([&]() { UBlueprintToolset::CreateNode(Graph, TEXT("NoSuchCategory|NoSuchNode"), FIntPoint::ZeroValue); });
			TestTrue(TEXT("Says nothing matches"), Error.Contains(TEXT("No reference matches the palette id")));
			TestTrue(TEXT("Points at FindNodeReferences"), Error.Contains(TEXT("FindNodeReferences")));
		});

		It(TEXT("CreateNode refuses the toolset-only palette prefixes, naming what to use instead"), [this]()
		{
			UBlueprint* Blueprint = CreateActorBlueprint();
			UEdGraph* Graph = EventGraph(Blueprint);
			FString Error = CaptureError([&]() { UBlueprintToolset::CreateNode(Graph, TEXT("AddEvent|Custom|Foo"), FIntPoint::ZeroValue); });
			TestTrue(TEXT("AddEvent| names AddEvent"), Error.Contains(TEXT("AddEvent")) && Error.Contains(TEXT("not accepted")));
			TestTrue(TEXT("AddEvent|Custom| says what to pass to AddEvent"), Error.Contains(TEXT("\"Custom|Foo\"")));
			Error = CaptureError([&]() { UBlueprintToolset::CreateNode(Graph, TEXT("AddEvent|ReceiveBeginPlay"), FIntPoint::ZeroValue); });
			TestTrue(TEXT("AddEvent|<Name> says to pass the event's name or its entry reference"), Error.Contains(TEXT("FindNodeReferences")) && Error.Contains(TEXT("ReceiveBeginPlay")));

			Error = CaptureError([&]() { UBlueprintToolset::CreateNode(Graph, TEXT("Variables|Default|GetHealth"), FIntPoint::ZeroValue); });
			TestTrue(TEXT("Variables| getter names its reference"), Error.Contains(TEXT("\"self.Health\"")));
			Error = CaptureError([&]() { UBlueprintToolset::CreateNode(Graph, TEXT("Variables|SetHealth"), FIntPoint::ZeroValue); });
			TestTrue(TEXT("Variables| setter names its reference"), Error.Contains(TEXT("\"set self.Health\"")));

			Error = CaptureError([&]() { UBlueprintToolset::CreateNode(Graph, TEXT("Default|EventDispatcherOnDamaged"), FIntPoint::ZeroValue); });
			TestTrue(TEXT("A dispatcher event names AddEvent"), Error.Contains(TEXT("AddEvent")) && Error.Contains(TEXT("not accepted")));
			TestTrue(TEXT("A dispatcher event points at the entry reference FindNodeReferences returns"), Error.Contains(TEXT("FindNodeReferences")));

			UEdGraph* FuncGraph = UBlueprintToolset::AddFunctionGraph(Blueprint, TEXT("MyFunc"), {});
			Error = CaptureError([&]() { UBlueprintToolset::CreateNode(FuncGraph, TEXT("|CallParentFunction"), FIntPoint::ZeroValue); });
			TestTrue(TEXT("|CallParentFunction names the parent reference"), Error.Contains(TEXT("\"parent.MyFunc\"")));
		});

		It(TEXT("CreateNode sends entry points to AddEvent and says it cannot create timelines or add-component nodes"), [this]()
		{
			UEdGraph* Graph = EventGraph(CreateActorBlueprint());
			for (const TCHAR* EntryReference : { TEXT("entry self.ReceiveBeginPlay"), TEXT("entry Custom|Foo"), TEXT("Custom|Foo"), TEXT("Key|F5") })
			{
				const FString Error = CaptureError([&]() { UBlueprintToolset::CreateNode(Graph, EntryReference, FIntPoint::ZeroValue); });
				TestTrue(FString::Printf(TEXT("%s names AddEvent"), EntryReference), Error.Contains(TEXT("AddEvent")));
				TestFalse(FString::Printf(TEXT("%s does not name the library function"), EntryReference), Error.Contains(TEXT("CreateEntryPoint")));
				TestFalse(FString::Printf(TEXT("%s is not described as a palette id"), EntryReference), Error.Contains(TEXT("palette id")));
			}
			for (const TCHAR* TimelineReference : { TEXT("|Timeline"), TEXT("Timeline|Fade") })
			{
				const FString Error = CaptureError([&]() { UBlueprintToolset::CreateNode(Graph, TimelineReference, FIntPoint::ZeroValue); });
				TestTrue(FString::Printf(TEXT("%s cannot be created"), TimelineReference), Error.Contains(TEXT("CreateNode cannot create")));
				TestTrue(FString::Printf(TEXT("%s names the script function"), TimelineReference), Error.Contains(TEXT("unreal.BlueprintEditorLibrary.add_timeline")));
				TestFalse(FString::Printf(TEXT("%s is not described as a palette id"), TimelineReference), Error.Contains(TEXT("palette id")));
				TestFalse(FString::Printf(TEXT("%s names no missing tool"), TimelineReference), Error.Contains(TEXT("with AddTimeline")));
			}
			for (const TCHAR* ComponentReference : { TEXT("|AddComponent"), TEXT("AddComponent|Mesh") })
			{
				const FString Error = CaptureError([&]() { UBlueprintToolset::CreateNode(Graph, ComponentReference, FIntPoint::ZeroValue); });
				TestTrue(FString::Printf(TEXT("%s cannot be created"), ComponentReference), Error.Contains(TEXT("CreateNode cannot create")));
				TestTrue(FString::Printf(TEXT("%s names the script function"), ComponentReference), Error.Contains(TEXT("unreal.BlueprintEditorLibrary.add_component_node")));
				TestFalse(FString::Printf(TEXT("%s is not described as a palette id"), ComponentReference), Error.Contains(TEXT("palette id")));
			}
		});

		It(TEXT("CreateNode creates a family reference shaped like a palette id"), [this]()
		{
			UEdGraph* Graph = EventGraph(CreateActorBlueprint());
			UEdGraphNode* Node = UBlueprintToolset::CreateNode(Graph, TEXT("InstancedStruct|MakeInstancedStruct"), FIntPoint::ZeroValue);
			if (TestNotNull(TEXT("Created"), Node))
			{
				TestEqual(TEXT("Reads back"), NodeInfo(Node).Reference, FString(TEXT("InstancedStruct|MakeInstancedStruct")));
			}
		});

		It(TEXT("GetNodeInfos reads a timeline's reference and anchor name"), [this]()
		{
			UEdGraph* Graph = EventGraph(CreateActorBlueprint());
			UEdGraphNode* Timeline = UBlueprintEditorLibrary::AddTimeline(Graph, TEXT("FadeTimeline"), FVector2D::ZeroVector);
			if (TestNotNull(TEXT("Timeline added"), Timeline))
			{
				const FBlueprintNodeInfo Info = NodeInfo(Timeline);
				TestEqual(TEXT("Reference"), Info.Reference, FString(TEXT("|Timeline")));
				TestEqual(TEXT("Anchor name"), Info.AnchorName, FString(TEXT("FadeTimeline")));
			}
		});

		It(TEXT("CreateNode surfaces the library's error for an unresolved reference"), [this]()
		{
			UEdGraph* Graph = EventGraph(CreateActorBlueprint());
			const FString Error = CaptureError([&]() { UBlueprintToolset::CreateNode(Graph, TEXT("KismetSystemLibrary.NoSuchFunction"), FIntPoint::ZeroValue); });
			TestTrue(TEXT("Names the reference"), Error.Contains(TEXT("NoSuchFunction")));
			TestFalse(TEXT("Not a palette refusal"), Error.Contains(TEXT("Palette type ids")));
		});

		It(TEXT("a reference found from palette text creates through CreateNode"), [this]()
		{
			UEdGraph* Graph = EventGraph(CreateActorBlueprint());
			const TArray<FBlueprintNodeReferenceMatch> Matches = UBlueprintEditorLibrary::FindReferencesForPaletteEntry(Graph, TEXT("Development|PrintString"));
			if (!TestTrue(TEXT("Has a match"), Matches.Num() >= 1))
			{
				return;
			}
			UEdGraphNode* Node = UBlueprintToolset::CreateNode(Graph, Matches[0].Reference, FIntPoint::ZeroValue);
			if (TestNotNull(TEXT("Created"), Node))
			{
				TestEqual(TEXT("Reads back as the match"), NodeInfo(Node).Reference, Matches[0].Reference);
			}
		});

		It(TEXT("GetNodeTypePins returns a reference's pins without changing the Blueprint, and refuses palette ids"), [this]()
		{
			UBlueprint* Blueprint = CreateActorBlueprint();
			UEdGraph* Graph = EventGraph(Blueprint);
			const int32 NodesBefore = Graph->Nodes.Num();
			Blueprint->GetOutermost()->SetDirtyFlag(false);
			const FBlueprintNodeInfo Info = UBlueprintToolset::GetNodeTypePins(Graph, TEXT("KismetSystemLibrary.PrintString"));
			TestFalse(TEXT("Has InString"), FindPin(Info, TEXT("InString"), true).Name.IsEmpty());
			TestFalse(TEXT("Has then"), FindPin(Info, TEXT("then"), false).Name.IsEmpty());
			TestEqual(TEXT("Reference"), Info.Reference, FString(TEXT("KismetSystemLibrary.PrintString")));
			TestEqual(TEXT("No node left behind"), Graph->Nodes.Num(), NodesBefore);
			TestFalse(TEXT("Does not dirty the package"), Blueprint->GetOutermost()->IsDirty());

			FString Error = CaptureError([&]() { UBlueprintToolset::GetNodeTypePins(Graph, TEXT("Development|PrintString")); });
			TestTrue(TEXT("Refuses a palette id with its references"), Error.Contains(TEXT("KismetSystemLibrary.PrintString")));
			Error = CaptureError([&]() { UBlueprintToolset::GetNodeTypePins(Graph, TEXT("entry self.ReceiveBeginPlay")); });
			TestTrue(TEXT("Sends an entry point to AddEvent"), Error.Contains(TEXT("AddEvent")));
			Error = CaptureError([&]() { UBlueprintToolset::GetNodeTypePins(Graph, TEXT("KismetSystemLibrary.NoSuchFunction")); });
			TestFalse(TEXT("Raises for an unresolved reference"), Error.IsEmpty());
			TestEqual(TEXT("Still no node left behind"), Graph->Nodes.Num(), NodesBefore);
			TestFalse(TEXT("Still not dirty"), Blueprint->GetOutermost()->IsDirty());
		});

		It(TEXT("FindNodeReferences finds references by palette text, narrowed by context pins"), [this]()
		{
			UEdGraph* Graph = EventGraph(CreateActorBlueprint());
			auto HasPrintString = [](const TArray<FBlueprintNodeReferenceMatch>& Matches)
			{
				return Matches.ContainsByPredicate([](const FBlueprintNodeReferenceMatch& Match) { return Match.Reference == TEXT("KismetSystemLibrary.PrintString"); });
			};
			const TArray<FBlueprintNodeReferenceMatch> ByText = UBlueprintToolset::FindNodeReferences(Graph, TEXT("print string"), {});
			TestTrue(TEXT("Finds PrintString by its menu text"), HasPrintString(ByText));

			UEdGraphNode* ToLower = UBlueprintToolset::CreateNode(Graph, TEXT("KismetStringLibrary.ToLower"), FIntPoint::ZeroValue);
			const TArray<FBlueprintPinID> ContextPins { NodeInfo(ToLower).OutputPins[0].PinId };
			const TArray<FBlueprintNodeReferenceMatch> Unfiltered = UBlueprintToolset::FindNodeReferences(Graph, TEXT("string"), {});
			const TArray<FBlueprintNodeReferenceMatch> FromPins = UBlueprintToolset::FindNodeReferences(Graph, TEXT("string"), ContextPins);
			TestTrue(TEXT("A string output still finds PrintString"), HasPrintString(FromPins));
			TestTrue(TEXT("Context pins narrow the matches"), FromPins.Num() > 0 && FromPins.Num() < Unfiltered.Num());

			FBlueprintPinID BadPin = ContextPins[0];
			BadPin.IndexId = 99;
			const FString Error = CaptureError([&]() { UBlueprintToolset::FindNodeReferences(Graph, TEXT("string"), TArray<FBlueprintPinID>{ BadPin }); });
			TestTrue(TEXT("A bad context pin raises"), Error.Contains(TEXT("index 99")));

			UEdGraph* OtherGraph = EventGraph(CreateActorBlueprint());
			const FString ForeignError = CaptureError([&]() { UBlueprintToolset::FindNodeReferences(OtherGraph, TEXT("string"), ContextPins); });
			TestTrue(TEXT("A context pin on a node outside the graph names both graphs"),
				ForeignError.Contains(Graph->GetName()) && ForeignError.Contains(TEXT("not in graph")) && ForeignError.Contains(ToLower->GetName()));
		});

		It(TEXT("FindNodeReferences refuses a query with nothing to match"), [this]()
		{
			UEdGraph* Graph = EventGraph(CreateActorBlueprint());
			for (const TCHAR* Query : { TEXT(""), TEXT("   ") })
			{
				const FString Error = CaptureError([&]() { UBlueprintToolset::FindNodeReferences(Graph, Query, {}); });
				TestTrue(FString::Printf(TEXT("\"%s\" raises an error naming the query"), Query), Error.Contains(TEXT("Query")));
			}
		});

		It(TEXT("FindReferencesForPaletteEntry maps palette text and old palette ids to references"), [this]()
		{
			UEdGraph* Graph = EventGraph(CreateActorBlueprint());
			for (const TCHAR* MenuText : { TEXT("Development|PrintString"), TEXT("Print String") })
			{
				const TArray<FBlueprintNodeReferenceMatch> Matches = UBlueprintToolset::FindReferencesForPaletteEntry(Graph, MenuText);
				TestTrue(FString::Printf(TEXT("'%s' finds PrintString"), MenuText), Matches.ContainsByPredicate(
					[](const FBlueprintNodeReferenceMatch& Match) { return Match.Reference == TEXT("KismetSystemLibrary.PrintString"); }));
			}
			TestFalse(TEXT("A null graph raises"), CaptureError([]() { UBlueprintToolset::FindReferencesForPaletteEntry(nullptr, TEXT("Print String")); }).IsEmpty());
		});

		It(TEXT("the palette-id functions are script-only and keep the palette id form"), [this]()
		{
			for (const TCHAR* AgentTool : { TEXT("CreateNode"), TEXT("GetNodeTypePins"), TEXT("GetNodeInfos"), TEXT("FindNodeReferences"), TEXT("FindReferencesForPaletteEntry") })
			{
				const UFunction* Function = UBlueprintToolset::StaticClass()->FindFunctionByName(AgentTool);
				TestTrue(FString::Printf(TEXT("%s is AICallable"), AgentTool), Function && Function->HasMetaData(TEXT("AICallable")));
			}
			for (const TCHAR* ScriptOnly : { TEXT("CreateNodeByPaletteId"), TEXT("GetNodeTypePinsByPaletteId"), TEXT("GetNodeTypeId"), TEXT("FindNodeTypes"), TEXT("FindNodeCategories") })
			{
				const UFunction* Function = UBlueprintToolset::StaticClass()->FindFunctionByName(ScriptOnly);
				TestTrue(FString::Printf(TEXT("%s exists"), ScriptOnly), Function != nullptr);
				TestFalse(FString::Printf(TEXT("%s is not AICallable"), ScriptOnly), Function && Function->HasMetaData(TEXT("AICallable")));
			}

			UBlueprint* Blueprint = CreateActorBlueprint();
			UEdGraph* Graph = EventGraph(Blueprint);
			UEdGraphNode* Node = UBlueprintToolset::CreateNodeByPaletteId(Graph, TEXT("Development|PrintString"), FIntPoint::ZeroValue);
			if (TestNotNull(TEXT("Creates by palette id"), Node))
			{
				TestEqual(TEXT("Palette id reads back"), UBlueprintToolset::GetNodeTypeId(Node), FString(TEXT("Development|PrintString")));
			}
			const FBlueprintNodeInfo Info = UBlueprintToolset::GetNodeTypePinsByPaletteId(Graph, TEXT("Development|PrintString"));
			TestFalse(TEXT("Pins by palette id"), FindPin(Info, TEXT("InString"), true).Name.IsEmpty());
		});
	});

	// -------------------------------------------------------------------------
	// Node queries
	// -------------------------------------------------------------------------

	Describe(TEXT("Node creation, queries, pins"), [this]()
	{
		It(TEXT("adds and finds a node by reference, reading back its NodeInfo"), [this]()
		{
			UBlueprint* Blueprint = CreateActorBlueprint();
			UEdGraph* Graph = EventGraph(Blueprint);
			UEdGraphNode* Added = UBlueprintToolset::CreateNode(Graph, TEXT("KismetSystemLibrary.PrintString"), FIntPoint(1, 2));
			TestNotNull(TEXT("Created"), Added);
			TestTrue(TEXT("Findable"), UBlueprintToolset::FindNodes(Graph).Contains(Added));
			FBlueprintNodeInfo Info = NodeInfo(Added);
			TestEqual(TEXT("Node matches"), Info.Node.Get(), Added);
			TestEqual(TEXT("Position"), Info.Position, FIntPoint(1, 2));
			TestEqual(TEXT("Reference"), Info.Reference, FString(TEXT("KismetSystemLibrary.PrintString")));
		});

		It(TEXT("deletes a node"), [this]()
		{
			UBlueprint* Blueprint = CreateActorBlueprint();
			UEdGraph* Graph = EventGraph(Blueprint);
			UEdGraphNode* Added = UBlueprintToolset::CreateNode(Graph, TEXT("KismetSystemLibrary.PrintString"), FIntPoint(1, 2));
			UBlueprintToolset::DeleteNode(Added);
			TestFalse(TEXT("Gone"), UBlueprintToolset::FindNodes(Graph).Contains(Added));
		});

		It(TEXT("creates a macro node by reference and reads it back"), [this]()
		{
			UBlueprint* Blueprint = CreateActorBlueprint();
			UEdGraph* Graph = EventGraph(Blueprint);
			UEdGraphNode* Node = UBlueprintToolset::CreateNode(Graph, TEXT("/Engine/EditorBlueprintResources/StandardMacros.ForLoop"), FIntPoint(100, 100));
			TestNotNull(TEXT("Created"), Node);
			TestTrue(TEXT("Findable"), UBlueprintToolset::FindNodes(Graph).Contains(Node));
			TestEqual(TEXT("Reference"), NodeInfo(Node).Reference, FString(TEXT("/Engine/EditorBlueprintResources/StandardMacros.ForLoop")));
		});

		It(TEXT("FindNodeTypes finds by name, is cached, includes macros, supports context pins"), [this]()
		{
			UBlueprint* Blueprint = CreateActorBlueprint();
			UEdGraph* Graph = EventGraph(Blueprint);
			TArray<FString> Types = UBlueprintToolset::FindNodeTypes(Graph, TEXT("Development|PrintString"), {});
			TestTrue(TEXT("Found by full name"), Types.Contains(TEXT("Development|PrintString")));
			Types = UBlueprintToolset::FindNodeTypes(Graph, TEXT("Devel"), {});
			TestTrue(TEXT("Found by partial name"), Types.Contains(TEXT("Development|PrintString")));
			Types = UBlueprintToolset::FindNodeTypes(Graph, TEXT("Utilities|FlowControl|ForLoop"), {});
			TestTrue(TEXT("Includes macro"), Types.Contains(TEXT("Utilities|FlowControl|ForLoop")));

			UEdGraphNode* ToLower = UBlueprintToolset::CreateNode(Graph, TEXT("KismetStringLibrary.ToLower"), FIntPoint(1, 2));
			FBlueprintNodeInfo Info = NodeInfo(ToLower);
			TArray<FBlueprintPinID> ContextPins { Info.OutputPins[0].PinId };
			Types = UBlueprintToolset::FindNodeTypes(Graph, FString(), ContextPins);
			TestTrue(TEXT("Context-pin search finds compatible node"), Types.Contains(TEXT("Development|PrintString")));
		});

		It(TEXT("FindNodeTypes does not dirty the package, plain or with context pins, even rebuilding the node-type cache"), [this]()
		{
			// A fresh Blueprint/graph, not a reused one - the node-type cache being cold here
			// forces find_node_types down its real rebuild path (spawn/remove throwaway nodes via
			// ListAvailableNodes), which is exactly the path FPreservePackageDirty needs to cover.
			UBlueprint* Blueprint = CreateActorBlueprint();
			UEdGraph* Graph = EventGraph(Blueprint);
			UEdGraphNode* ToLower = UBlueprintToolset::CreateNode(Graph, TEXT("KismetStringLibrary.ToLower"), FIntPoint(1, 2));
			TArray<FBlueprintPinID> ContextPins { NodeInfo(ToLower).OutputPins[0].PinId };
			UBlueprintToolset::CompileBlueprint(Blueprint, false);

			Blueprint->GetOutermost()->SetDirtyFlag(false);
			UBlueprintToolset::FindNodeTypes(Graph, TEXT("Development|PrintString"), {});
			TestFalse(TEXT("Plain search does not dirty the package"), Blueprint->GetOutermost()->IsDirty());

			Blueprint->GetOutermost()->SetDirtyFlag(false);
			UBlueprintToolset::FindNodeTypes(Graph, FString(), ContextPins);
			TestFalse(TEXT("Context-pin search does not dirty the package"), Blueprint->GetOutermost()->IsDirty());
		});

		It(TEXT("FindNodeCategories finds by name, includes macro categories, supports context pins"), [this]()
		{
			UBlueprint* Blueprint = CreateActorBlueprint();
			UEdGraph* Graph = EventGraph(Blueprint);
			TArray<FString> Categories = UBlueprintToolset::FindNodeCategories(Graph, FString(TEXT("Utilities|FlowControl")), {});
			TestTrue(TEXT("Includes macro category"), Categories.Contains(TEXT("Utilities|FlowControl")));
			Categories = UBlueprintToolset::FindNodeCategories(Graph, FString(TEXT("Utilities")), {});
			TestTrue(TEXT("Has Utilities|Operators"), Categories.Contains(TEXT("Utilities|Operators")));

			UEdGraphNode* ToLower = UBlueprintToolset::CreateNode(Graph, TEXT("KismetStringLibrary.ToLower"), FIntPoint(1, 2));
			FBlueprintNodeInfo Info = NodeInfo(ToLower);
			TArray<FBlueprintPinID> ContextPins { Info.OutputPins[0].PinId };
			Categories = UBlueprintToolset::FindNodeCategories(Graph, FString(), ContextPins);
			TestTrue(TEXT("Context-pin search finds Development"), Categories.Contains(TEXT("Development")));
		});

		It(TEXT("a stale fingerprint on one graph invalidates sibling graphs"), [this]()
		{
			UBlueprint* Blueprint = CreateActorBlueprint();
			UEdGraph* Graph = EventGraph(Blueprint);
			UEdGraph* FuncGraph = UBlueprintToolset::AddFunctionGraph(Blueprint, TEXT("MyFunction"), {});
			UBlueprintToolset::FindNodeTypes(Graph, FString(), {});
			UBlueprintToolset::FindNodeTypes(FuncGraph, FString(), {});
			// Simulate a UI-side variable addition; the next find_node_types call must still
			// see the change (the whole point of the fingerprint invalidation).
			UBlueprintToolset::AddVariable(Blueprint, TEXT("UIVar"), TEXT("int"), {});
			TArray<FString> After = UBlueprintToolset::FindNodeTypes(Graph, TEXT("Variables"), {});
			TestTrue(TEXT("Sees new variable's accessor"),
				After.ContainsByPredicate([](const FString& S) { return S.Contains(TEXT("UIVar")); }));
		});

		It(TEXT("find_nodes filters by title, class, both, or neither; entry_points_only"), [this]()
		{
			UBlueprint* Blueprint = CreateActorBlueprint();
			UEdGraph* Graph = EventGraph(Blueprint);
			UBlueprintToolset::CreateNode(Graph, TEXT("KismetSystemLibrary.PrintString"), FIntPoint::ZeroValue);
			TArray<UEdGraphNode*> ByTitle = UBlueprintToolset::FindNodes(Graph, FString(TEXT("print")), nullptr, false);
			TestTrue(TEXT("Found by title"), ByTitle.Num() > 0);

			TArray<UEdGraphNode*> ByClass = UBlueprintToolset::FindNodes(Graph, FString(), UK2Node_Event::StaticClass(), false);
			TestTrue(TEXT("Found events"), ByClass.Num() > 0);
			for (UEdGraphNode* N : ByClass) { TestTrue(TEXT("Is event"), N->IsA<UK2Node_Event>()); }

			TArray<UEdGraphNode*> NoMatch = UBlueprintToolset::FindNodes(Graph, FString(TEXT("zzznomatch")), nullptr, false);
			TestEqual(TEXT("Empty"), NoMatch.Num(), 0);

			TArray<UEdGraphNode*> EntryPoints = UBlueprintToolset::FindNodes(Graph, FString(), nullptr, true);
			TestTrue(TEXT("Has entry points"), EntryPoints.Num() > 0);
			for (UEdGraphNode* N : EntryPoints) { TestTrue(TEXT("Is event"), N->IsA<UK2Node_Event>()); }

			UEdGraph* FuncGraph = UBlueprintToolset::AddFunctionGraph(Blueprint, TEXT("MyFunction"), {});
			TArray<UEdGraphNode*> FuncEntries = UBlueprintToolset::FindNodes(FuncGraph, FString(), nullptr, true);
			TestEqual(TEXT("Single entry"), FuncEntries.Num(), 1);
			TestTrue(TEXT("Is FunctionEntry"), FuncEntries[0]->IsA<UK2Node_FunctionEntry>());
		});

		It(TEXT("get_connected_subgraph returns only reachable nodes"), [this]()
		{
			UBlueprint* Blueprint = CreateActorBlueprint();
			UEdGraph* Graph = EventGraph(Blueprint);
			TArray<UEdGraphNode*> Events = UBlueprintToolset::FindNodes(Graph, FString(), UK2Node_Event::StaticClass(), false);
			if (!TestTrue(TEXT("At least 2 events"), Events.Num() >= 2)) { return; }
			UEdGraphNode* FirstEvent = Events[0];
			UEdGraphNode* SecondEvent = Events[1];
			UEdGraphNode* PrintNode = UBlueprintToolset::CreateNode(Graph, TEXT("KismetSystemLibrary.PrintString"), FIntPoint(300, 0));
			UBlueprintToolset::ConnectPins(
				FindPin(NodeInfo(FirstEvent), TEXT("then"), false).PinId,
				FindPin(NodeInfo(PrintNode), TEXT("execute"), true).PinId);
			TArray<FBlueprintNodeInfo> FirstSub = UBlueprintToolset::GetConnectedSubgraph(FirstEvent);
			bool bHasFirst = false, bHasPrint = false;
			for (const FBlueprintNodeInfo& I : FirstSub) { bHasFirst |= (I.Node == FirstEvent); bHasPrint |= (I.Node == PrintNode); }
			TestTrue(TEXT("First subgraph has event"), bHasFirst);
			TestTrue(TEXT("First subgraph has print"), bHasPrint);
			TArray<FBlueprintNodeInfo> SecondSub = UBlueprintToolset::GetConnectedSubgraph(SecondEvent);
			bool bSecondHasPrint = false;
			for (const FBlueprintNodeInfo& I : SecondSub) { bSecondHasPrint |= (I.Node == PrintNode); }
			TestFalse(TEXT("Second subgraph does not have print"), bSecondHasPrint);

			UEdGraphNode* Isolated = UBlueprintToolset::CreateNode(Graph, TEXT("KismetSystemLibrary.PrintString"), FIntPoint::ZeroValue);
			TArray<FBlueprintNodeInfo> IsolatedSub = UBlueprintToolset::GetConnectedSubgraph(Isolated);
			TestEqual(TEXT("Just itself"), IsolatedSub.Num(), 1);
		});

		It(TEXT("get_node_type_pins returns pins for a known type and raises for an unknown one, without dirtying"), [this]()
		{
			UBlueprint* Blueprint = CreateActorBlueprint();
			UEdGraph* Graph = EventGraph(Blueprint);
			Blueprint->GetOutermost()->SetDirtyFlag(false);
			FBlueprintNodeInfo Info = UBlueprintToolset::GetNodeTypePins(Graph, TEXT("KismetSystemLibrary.PrintString"));
			TestFalse(TEXT("Has InString"), FindPin(Info, TEXT("InString"), true).Name.IsEmpty());
			TestFalse(TEXT("Has then"), FindPin(Info, TEXT("then"), false).Name.IsEmpty());
			const FString Error = CaptureError([&]() { UBlueprintToolset::GetNodeTypePins(Graph, TEXT("KismetSystemLibrary.NoSuchNode")); });
			TestFalse(TEXT("Raises"), Error.IsEmpty());
			TestFalse(TEXT("Does not dirty the package"), Blueprint->GetOutermost()->IsDirty());
		});

		It(TEXT("get_node_infos returns one NodeInfo per supplied node"), [this]()
		{
			UBlueprint* Blueprint = CreateActorBlueprint();
			UEdGraph* Graph = EventGraph(Blueprint);
			TArray<UEdGraphNode*> Nodes = UBlueprintToolset::FindNodes(Graph);
			TArray<FBlueprintNodeInfo> Infos = UBlueprintToolset::GetNodeInfos(Nodes);
			TestEqual(TEXT("Same count"), Infos.Num(), Nodes.Num());
			for (const FBlueprintNodeInfo& I : Infos) { TestTrue(TEXT("Node in list"), Nodes.Contains(I.Node)); }
		});

		It(TEXT("SetNodePosition moves a node"), [this]()
		{
			UBlueprint* Blueprint = CreateActorBlueprint();
			UEdGraph* Graph = EventGraph(Blueprint);
			UEdGraphNode* Node = UBlueprintToolset::CreateNode(Graph, TEXT("KismetSystemLibrary.PrintString"), FIntPoint(1, 2));
			UBlueprintToolset::SetNodePosition(Node, FIntPoint(100, 200));
			TestEqual(TEXT("Moved"), NodeInfo(Node).Position, FIntPoint(100, 200));
		});

		It(TEXT("add/remove node pin round-trips the new pin's index"), [this]()
		{
			UBlueprint* Blueprint = CreateActorBlueprint();
			UEdGraph* Graph = EventGraph(Blueprint);
			UEdGraphNode* Node = UBlueprintToolset::CreateNode(Graph, TEXT("|ExecutionSequence"), FIntPoint::ZeroValue);
			const int32 BeforeCount = NodeInfo(Node).OutputPins.Num();
			FBlueprintPinID NewPin = UBlueprintToolset::AddNodePin(Node);
			const TArray<FBlueprintPinInfo>& AfterPins = NodeInfo(Node).OutputPins;
			TestEqual(TEXT("One more pin"), AfterPins.Num(), BeforeCount + 1);
			UBlueprintToolset::RemoveNodePin(Node, NewPin);
			TestEqual(TEXT("Back to original count"), NodeInfo(Node).OutputPins.Num(), BeforeCount);
		});

		It(TEXT("retarget_node_class updates a node's class reference and marks the package dirty"), [this]()
		{
			UBlueprint* Blueprint = CreateActorBlueprint();
			UEdGraph* Graph = EventGraph(Blueprint);
			UEdGraphNode* CastNode = UBlueprintToolset::CreateNode(Graph, TEXT("cast Actor"), FIntPoint::ZeroValue);
			UBlueprintToolset::RetargetNodeClass(CastNode, AActor::StaticClass(), APawn::StaticClass());
			TestEqual(TEXT("Reference names Pawn"), NodeInfo(CastNode).Reference, FString(TEXT("cast Pawn")));
		});

		It(TEXT("retarget_node_class raises for unsupported node types or a mismatched old_class"), [this]()
		{
			UBlueprint* Blueprint = CreateActorBlueprint();
			UEdGraph* Graph = EventGraph(Blueprint);
			UEdGraphNode* MacroNode = UBlueprintToolset::CreateNode(Graph, TEXT("/Engine/EditorBlueprintResources/StandardMacros.ForLoop"), FIntPoint::ZeroValue);
			FString Error = CaptureError([&]() { UBlueprintToolset::RetargetNodeClass(MacroNode, AActor::StaticClass(), APawn::StaticClass()); });
			TestFalse(TEXT("Unsupported raises"), Error.IsEmpty());
			UEdGraphNode* CastNode = UBlueprintToolset::CreateNode(Graph, TEXT("cast Actor"), FIntPoint::ZeroValue);
			Error = CaptureError([&]() { UBlueprintToolset::RetargetNodeClass(CastNode, APawn::StaticClass(), ACharacter::StaticClass()); });
			TestFalse(TEXT("Wrong old_class raises"), Error.IsEmpty());
		});

		It(TEXT("create_node with a parent reference adds a call node to an override graph, raising with no parent"), [this]()
		{
			UBlueprint* Parent = CreateActorBlueprint(TEXT("Parent"));
			UEdGraph* ParentFunc = UBlueprintToolset::AddFunctionGraph(Parent, TEXT("MyFunc"), {});
			UBlueprintToolset::AddFunctionParam(ParentFunc, TEXT("Out"), TEXT("int"), false, {});
			UBlueprintToolset::CompileBlueprint(Parent, false);
			UBlueprint* Child = CreateActorBlueprint(TEXT("Child"));
			UBlueprintToolset::SetParent(Child, Parent->GeneratedClass);
			UBlueprintToolset::CompileBlueprint(Child, false);
			UEdGraph* Override = UBlueprintToolset::AddFunctionGraph(Child, TEXT("MyFunc"), {});
			UEdGraphNode* Node = UBlueprintToolset::CreateNode(Override, TEXT("parent.MyFunc"), FIntPoint(300, 0));
			TestTrue(TEXT("Is CallParentFunction"), Node && Node->IsA<UK2Node_CallParentFunction>());
			TestEqual(TEXT("Reference round-trips"), NodeInfo(Node).Reference, FString(TEXT("parent.MyFunc")));
			UBlueprintToolset::CompileBlueprint(Child, false);

			UEdGraph* NoParentGraph = UBlueprintToolset::AddFunctionGraph(Child, TEXT("BrandNewFunc"), {});
			const FString Error = CaptureError([&]() { UBlueprintToolset::CreateNode(NoParentGraph, TEXT("parent.BrandNewFunc"), FIntPoint(300, 0)); });
			TestFalse(TEXT("Raises with no parent"), Error.IsEmpty());
		});

		It(TEXT("declaring_class disambiguates between siblings sharing a function or dispatcher name"), [this]()
		{
			UBlueprint* Blueprint = CreateActorBlueprint();
			UBlueprint* Sibling = CreateActorBlueprint(TEXT("Sibling"));
			UBlueprintToolset::AddFunctionGraph(Blueprint, TEXT("SharedFunc"), {});
			UBlueprintToolset::CompileBlueprint(Blueprint, false);
			UBlueprintToolset::AddFunctionGraph(Sibling, TEXT("SharedFunc"), {});
			UBlueprintToolset::CompileBlueprint(Sibling, false);
			UEdGraph* EvtGraph = EventGraph(Blueprint);
			TArray<FString> Matching = UBlueprintToolset::FindNodeTypes(EvtGraph, TEXT("SharedFunc"), {});
			if (!TestTrue(TEXT("Some type_id matches"), Matching.Num() > 0)) { return; }
			bool bResolved = false;
			for (const FString& TypeId : Matching)
			{
				UEdGraphNode* Node = nullptr;
				CaptureError([&]() { Node = UBlueprintToolset::CreateNodeByPaletteId(EvtGraph, TypeId, FIntPoint::ZeroValue, Blueprint->GeneratedClass); });
				if (Node) { bResolved = true; break; }
			}
			TestTrue(TEXT("Resolved under declaring_class"), bResolved);

			// A fresh Blueprint/EventGraph here, not the one above: the node-type cache is keyed
			// by the queried Blueprint's own structural signature, which does not change when a
			// *different* (sibling) Blueprint gains a function - reusing EvtGraph above would
			// silently serve its now-stale FindNodeTypes("SharedFunc") result.
			UBlueprint* BlueprintB = CreateActorBlueprint(TEXT("DeclaringClassB"));
			UBlueprint* Sibling2 = CreateActorBlueprint(TEXT("Sibling2"));
			UBlueprintToolset::AddFunctionGraph(Sibling2, TEXT("BOnlyFunc"), {});
			UBlueprintToolset::CompileBlueprint(Sibling2, false);
			UEdGraph* EvtGraphB = EventGraph(BlueprintB);
			TArray<FString> BOnlyMatching = UBlueprintToolset::FindNodeTypes(EvtGraphB, TEXT("BOnlyFunc"), {});
			if (TestTrue(TEXT("BOnlyFunc visible"), BOnlyMatching.Num() > 0))
			{
				const FString Error = CaptureError([&]() {
					UBlueprintToolset::CreateNodeByPaletteId(EvtGraphB, BOnlyMatching[0], FIntPoint::ZeroValue, BlueprintB->GeneratedClass); });
				TestFalse(TEXT("Wrong declaring_class raises"), Error.IsEmpty());
			}

			UBlueprintToolset::AddEventDispatcher(Blueprint, TEXT("SharedDelegate"));
			UBlueprintToolset::CompileBlueprint(Blueprint, false);
			UBlueprintToolset::AddEventDispatcher(Sibling, TEXT("SharedDelegate"));
			UBlueprintToolset::CompileBlueprint(Sibling, false);
			UEdGraphNode* DelegateNode = UBlueprintToolset::CreateNodeByPaletteId(
				EvtGraph, TEXT("Default|CallSharedDelegate"), FIntPoint::ZeroValue, Blueprint->GeneratedClass);
			TestNotNull(TEXT("Delegate call resolved"), DelegateNode);
		});

		It(TEXT("AddEvent-family create_node forms: named custom event, default custom event, inherited override"), [this]()
		{
			UBlueprint* Blueprint = CreateActorBlueprint();
			UEdGraph* Graph = EventGraph(Blueprint);
			UEdGraphNode* Named = UBlueprintToolset::CreateNodeByPaletteId(Graph, TEXT("AddEvent|Custom|OnMyCustomEvent"), FIntPoint(100, 100));
			TestTrue(TEXT("Is custom event"), Named->IsA<UK2Node_CustomEvent>());
			TestEqual(TEXT("Type id round trips"), UBlueprintToolset::GetNodeTypeId(Named), FString(TEXT("AddEvent|Custom|OnMyCustomEvent")));

			UEdGraphNode* Overridden = UBlueprintToolset::CreateNodeByPaletteId(Graph, TEXT("AddEvent|EventBeginPlay"), FIntPoint(100, 100));
			TestTrue(TEXT("Is event"), Overridden->IsA<UK2Node_Event>());
			TestFalse(TEXT("Not custom"), Overridden->IsA<UK2Node_CustomEvent>());
			TestEqual(TEXT("Type id round trips"), UBlueprintToolset::GetNodeTypeId(Overridden), FString(TEXT("AddEvent|EventBeginPlay")));

			// The action database's own "Add Custom Event..." spawner (falls through to the
			// generic name-based create path, not the AddEvent|Custom| special case above).
			UEdGraphNode* Default = UBlueprintToolset::CreateNodeByPaletteId(Graph, TEXT("AddEvent|AddCustomEvent..."), FIntPoint(100, 100));
			TestTrue(TEXT("Default-named custom event created"), Default->IsA<UK2Node_CustomEvent>());
		});
	});

	// -------------------------------------------------------------------------
	// Pins
	// -------------------------------------------------------------------------

	Describe(TEXT("Pins: connect/disconnect/get/set value"), [this]()
	{
		It(TEXT("gets and sets a pin's value, dirtying the package"), [this]()
		{
			UBlueprint* Blueprint = CreateActorBlueprint();
			UEdGraph* Graph = EventGraph(Blueprint);
			UEdGraphNode* Node = UBlueprintToolset::CreateNode(Graph, TEXT("KismetSystemLibrary.PrintString"), FIntPoint(1, 2));
			const FBlueprintPinID Pin = NodeInfo(Node).InputPins[1].PinId;
			UBlueprintToolset::SetPinValue(Pin, TEXT("Hi there!"));
			TestEqual(TEXT("Value round-trips"), UBlueprintToolset::GetPinValue(Pin), FString(TEXT("Hi there!")));
		});

		It(TEXT("setting an exec pin's value raises"), [this]()
		{
			UBlueprint* Blueprint = CreateActorBlueprint();
			UEdGraph* Graph = EventGraph(Blueprint);
			UEdGraphNode* Node = UBlueprintToolset::CreateNode(Graph, TEXT("KismetSystemLibrary.PrintString"), FIntPoint(1, 2));
			const FBlueprintPinID ExecPin = NodeInfo(Node).InputPins[0].PinId;
			const FString Error = CaptureError([&]() { UBlueprintToolset::SetPinValue(ExecPin, TEXT("invalid")); });
			TestFalse(TEXT("Raises"), Error.IsEmpty());
		});

		It(TEXT("connects and then disconnects two pins"), [this]()
		{
			UBlueprint* Blueprint = CreateActorBlueprint();
			UEdGraph* Graph = EventGraph(Blueprint);
			UEdGraphNode* PrintNode = UBlueprintToolset::CreateNode(Graph, TEXT("KismetSystemLibrary.PrintString"), FIntPoint(200, 200));
			UEdGraphNode* ToLowerNode = UBlueprintToolset::CreateNode(Graph, TEXT("KismetStringLibrary.ToLower"), FIntPoint(100, 200));
			const FBlueprintPinID PrintPin = NodeInfo(PrintNode).InputPins[1].PinId;
			const FBlueprintPinID ToLowerPin = NodeInfo(ToLowerNode).OutputPins[0].PinId;
			UBlueprintToolset::ConnectPins(ToLowerPin, PrintPin);
			TestTrue(TEXT("Connected"), NodeInfo(ToLowerNode).OutputPins[0].ConnectedPins.Num() > 0);
			UBlueprintToolset::DisconnectPins(ToLowerPin, PrintPin);
			TestEqual(TEXT("Disconnected"), NodeInfo(ToLowerNode).OutputPins[0].ConnectedPins.Num(), 0);
		});

		It(TEXT("connecting an object to an input of one of its subclasses raises with a cast hint"), [this]()
		{
			UBlueprint* Blueprint = CreateActorBlueprint();
			FBlueprintEditorUtils::AddMemberVariable(Blueprint, TEXT("MyPawn"),
				FEdGraphPinType(UEdGraphSchema_K2::PC_Object, NAME_None, APawn::StaticClass(), EPinContainerType::None, false, FEdGraphTerminalType()));
			FKismetEditorUtilities::CompileBlueprint(Blueprint);
			UEdGraph* Graph = EventGraph(Blueprint);
			UEdGraphNode* SetNode = UBlueprintToolset::CreateNode(Graph, TEXT("set self.MyPawn"), FIntPoint(200, 0));
			UEdGraphNode* OwnerNode = UBlueprintToolset::CreateNode(Graph, TEXT("self.GetOwner"), FIntPoint::ZeroValue);
			const FString Error = CaptureError([this, OwnerNode, SetNode]()
			{
				UBlueprintToolset::ConnectPins(FindPin(NodeInfo(OwnerNode), TEXT("ReturnValue"), false).PinId, FindPin(NodeInfo(SetNode), TEXT("MyPawn"), true).PinId);
			});
			TestTrue(FString::Printf(TEXT("names the cast reference (got: %s)"), *Error), Error.Contains(TEXT("\"cast Pawn\"")));
			TestFalse(FString::Printf(TEXT("leaves out the pin lists (got: %s)"), *Error), Error.Contains(TEXT("Pins on")));
		});

		It(TEXT("connecting exec to data raises, blaming exec/data and listing only the requested side"), [this]()
		{
			UBlueprint* Blueprint = CreateActorBlueprint();
			UEdGraph* Graph = EventGraph(Blueprint);
			UEdGraphNode* PrintNode = UBlueprintToolset::CreateNode(Graph, TEXT("KismetSystemLibrary.PrintString"), FIntPoint(200, 200));
			UEdGraphNode* ToLowerNode = UBlueprintToolset::CreateNode(Graph, TEXT("KismetStringLibrary.ToLower"), FIntPoint(100, 200));
			const FBlueprintPinID ExecOut = NodeInfo(PrintNode).OutputPins[0].PinId;
			const FBlueprintPinID StringIn = NodeInfo(ToLowerNode).InputPins[0].PinId;
			const FString Message = CaptureError([&]() { UBlueprintToolset::ConnectPins(ExecOut, StringIn); });
			TestTrue(TEXT("Blames execution"), Message.ToLower().Contains(TEXT("execution")));
			TestTrue(TEXT("Restates output index"), Message.Contains(FString::Printf(TEXT("output[%d]"), ExecOut.IndexId)));
			TestTrue(TEXT("Restates input index"), Message.Contains(FString::Printf(TEXT("input[%d]"), StringIn.IndexId)));
			TestTrue(TEXT("Lists pins"), Message.Contains(TEXT("Pins on")));
			TestFalse(TEXT("Omits the non-requested side"), Message.Contains(TEXT("InString")));
		});

		It(TEXT("disconnecting an absent connection raises, restating both pins and listing existing connections"), [this]()
		{
			UBlueprint* Blueprint = CreateActorBlueprint();
			UEdGraph* Graph = EventGraph(Blueprint);
			UEdGraphNode* PrintNode = UBlueprintToolset::CreateNode(Graph, TEXT("KismetSystemLibrary.PrintString"), FIntPoint(200, 200));
			UEdGraphNode* ToLowerNode = UBlueprintToolset::CreateNode(Graph, TEXT("KismetStringLibrary.ToLower"), FIntPoint(100, 200));
			const FBlueprintPinID PrintPin = NodeInfo(PrintNode).InputPins[1].PinId;
			const FBlueprintPinID ToLowerPin = NodeInfo(ToLowerNode).OutputPins[0].PinId;
			FString Message = CaptureError([&]() { UBlueprintToolset::DisconnectPins(ToLowerPin, PrintPin); });
			TestTrue(TEXT("Not connected"), Message.Contains(TEXT("are not connected")));
			TestTrue(TEXT("Restates output"), Message.Contains(FString::Printf(TEXT("output[%d]"), ToLowerPin.IndexId)));
			TestTrue(TEXT("Restates input"), Message.Contains(FString::Printf(TEXT("input[%d]"), PrintPin.IndexId)));
			TestTrue(TEXT("Lists connections"), Message.Contains(TEXT("Connections on")));

			// A real connection elsewhere is surfaced to guide self-correction.
			UEdGraphNode* TickEvent = UBlueprintToolset::FindNodes(Graph)[2];
			const FBlueprintPinID TickExec = NodeInfo(TickEvent).OutputPins[1].PinId;
			const FBlueprintPinID PrintExecIn = NodeInfo(PrintNode).InputPins[0].PinId;
			UBlueprintToolset::ConnectPins(TickExec, PrintExecIn);
			Message = CaptureError([&]() { UBlueprintToolset::DisconnectPins(ToLowerPin, PrintPin); });
			TestTrue(TEXT("Still not connected"), Message.Contains(TEXT("are not connected")));
			TestTrue(TEXT("Shows the real wiring"), Message.Contains(TEXT(" -> ")));
		});

		It(TEXT("resolving an out-of-range pin index raises, listing available pins by index"), [this]()
		{
			UBlueprint* Blueprint = CreateActorBlueprint();
			UEdGraph* Graph = EventGraph(Blueprint);
			UEdGraphNode* ToLowerNode = UBlueprintToolset::CreateNode(Graph, TEXT("KismetStringLibrary.ToLower"), FIntPoint(100, 200));
			FBlueprintPinID BadPin = NodeInfo(ToLowerNode).InputPins[0].PinId;
			BadPin.IndexId = 99;
			const FString Message = CaptureError([&]() { UBlueprintToolset::GetPinValue(BadPin); });
			TestTrue(TEXT("Mentions index 99"), Message.Contains(TEXT("index 99")));
			TestTrue(TEXT("Mentions input[0]"), Message.Contains(TEXT("input[0]")));
		});
	});

	// -------------------------------------------------------------------------
	// Comment boxes
	// -------------------------------------------------------------------------

	Describe(TEXT("Comment boxes"), [this]()
	{
		It(TEXT("creates a standalone box at the rect's position and size, with a valid unique guid"), [this]()
		{
			UBlueprint* Blueprint = CreateActorBlueprint();
			UEdGraph* Graph = EventGraph(Blueprint);
			UEdGraphNode_Comment* CommentA = UBlueprintToolset::AddCommentBox(Graph, TEXT("A"), {}, FBox2D(FVector2D(100, 200), FVector2D(500, 400)), 50);
			TestNotNull(TEXT("Created"), CommentA);
			TestEqual(TEXT("Positioned at rect min"), CommentA->NodePosX, 100);
			TestEqual(TEXT("Positioned at rect min y"), CommentA->NodePosY, 200);

			UEdGraphNode_Comment* CommentB = UBlueprintToolset::AddCommentBox(Graph, TEXT("B"), {}, FBox2D(FVector2D(0, 0), FVector2D(600, 300)), 50);
			TestNotEqual(TEXT("Unique guid"), CommentA->NodeGuid, CommentB->NodeGuid);
			TestTrue(TEXT("Guid A valid"), CommentA->NodeGuid.IsValid());
			TestTrue(TEXT("Guid B valid"), CommentB->NodeGuid.IsValid());
		});

		It(TEXT("raises when given neither nodes nor a rect"), [this]()
		{
			UBlueprint* Blueprint = CreateActorBlueprint();
			UEdGraph* Graph = EventGraph(Blueprint);
			const FString Error = CaptureError([&]() { UBlueprintToolset::AddCommentBox(Graph, TEXT("Nowhere"), {}, {}, 50); });
			TestFalse(TEXT("Raises"), Error.IsEmpty());
		});

		It(TEXT("lists, gets/sets text on, and removes comment boxes"), [this]()
		{
			UBlueprint* Blueprint = CreateActorBlueprint();
			UEdGraph* Graph = EventGraph(Blueprint);
			TestEqual(TEXT("None initially"), UBlueprintToolset::ListCommentBoxes(Graph).Num(), 0);
			UEdGraphNode_Comment* A = UBlueprintToolset::AddCommentBox(Graph, TEXT("A"), {}, FBox2D(FVector2D(0, 0), FVector2D(400, 200)), 50);
			UEdGraphNode_Comment* B = UBlueprintToolset::AddCommentBox(Graph, TEXT("B"), {}, FBox2D(FVector2D(500, 0), FVector2D(900, 200)), 50);
			TArray<UEdGraphNode_Comment*> Boxes = UBlueprintToolset::ListCommentBoxes(Graph);
			TestTrue(TEXT("Has A"), Boxes.Contains(A));
			TestTrue(TEXT("Has B"), Boxes.Contains(B));
			TestEqual(TEXT("Count"), Boxes.Num(), 2);

			TestEqual(TEXT("Initial text"), UBlueprintToolset::GetCommentBoxText(A), FString(TEXT("A")));
			UBlueprintToolset::SetCommentBoxText(A, TEXT("Updated"));
			TestEqual(TEXT("Updated text"), UBlueprintToolset::GetCommentBoxText(A), FString(TEXT("Updated")));

			UBlueprintToolset::RemoveCommentBox(A);
			TestFalse(TEXT("Removed"), UBlueprintToolset::ListCommentBoxes(Graph).Contains(A));
		});

		It(TEXT("group mode wraps the given nodes, queryable via get_nodes_in_comment_box"), [this]()
		{
			UBlueprint* Blueprint = CreateActorBlueprint();
			UEdGraph* Graph = EventGraph(Blueprint);
			UEdGraphNode* NodeA = UBlueprintToolset::CreateNode(Graph, TEXT("KismetSystemLibrary.PrintString"), FIntPoint(100, 100));
			UEdGraphNode* NodeB = UBlueprintToolset::CreateNode(Graph, TEXT("KismetSystemLibrary.PrintString"), FIntPoint(500, 100));
			TArray<UEdGraphNode*> Members { NodeA, NodeB };
			UEdGraphNode_Comment* Comment = UBlueprintToolset::AddCommentBox(Graph, TEXT("Group"), Members, {}, 50);
			TestTrue(TEXT("Listed"), UBlueprintToolset::ListCommentBoxes(Graph).Contains(Comment));
			TArray<UEdGraphNode*> Contained = UBlueprintToolset::GetNodesInCommentBox(Comment);
			TestTrue(TEXT("Contains A"), Contained.Contains(NodeA));
			TestTrue(TEXT("Contains B"), Contained.Contains(NodeB));
		});
	});

	// -------------------------------------------------------------------------
	// ArrangeNodes
	// -------------------------------------------------------------------------

	Describe(TEXT("ArrangeNodes"), [this]()
	{
		It(TEXT("arranges a chain of nodes so no two end up overlapping"), [this]()
		{
			UBlueprint* Blueprint = CreateActorBlueprint();
			UEdGraph* Graph = EventGraph(Blueprint);
			UEdGraphNode* NodeA = UBlueprintToolset::CreateNode(Graph, TEXT("KismetSystemLibrary.PrintString"), FIntPoint::ZeroValue);
			UEdGraphNode* NodeB = UBlueprintToolset::CreateNode(Graph, TEXT("KismetSystemLibrary.PrintString"), FIntPoint::ZeroValue);
			UEdGraphNode* NodeC = UBlueprintToolset::CreateNode(Graph, TEXT("KismetSystemLibrary.PrintString"), FIntPoint::ZeroValue);
			UBlueprintToolset::ConnectPins(NodeInfo(NodeA).OutputPins[0].PinId, NodeInfo(NodeB).InputPins[0].PinId);
			UBlueprintToolset::ConnectPins(NodeInfo(NodeB).OutputPins[0].PinId, NodeInfo(NodeC).InputPins[0].PinId);

			TArray<UEdGraphNode*> ToArrange { NodeA, NodeB, NodeC };
			for (UEdGraphNode* Node : ToArrange)
			{
				UBlueprintToolset::SetNodePosition(Node, FIntPoint::ZeroValue);
			}

			UBlueprintToolset::ArrangeNodes(Graph, ToArrange);

			using namespace UE::EditorToolset;
			for (int32 i = 0; i < ToArrange.Num(); ++i)
			{
				for (int32 j = i + 1; j < ToArrange.Num(); ++j)
				{
					const FIntPoint PosI = NodeInfo(ToArrange[i]).Position;
					const FIntPoint PosJ = NodeInfo(ToArrange[j]).Position;
					const bool bSeparated = FMath::Abs(PosI.X - PosJ.X) >= LayeredLayout::HorizontalGap
						|| FMath::Abs(PosI.Y - PosJ.Y) >= LayeredLayout::VerticalGap;
					TestTrue(TEXT("Nodes do not overlap"), bSeparated);
				}
			}
		});

		It(TEXT("keeps a selection disconnected from the rest of the graph near its original position"), [this]()
		{
			UBlueprint* Blueprint = CreateActorBlueprint();
			UEdGraph* Graph = EventGraph(Blueprint);

			// Stands in for unrelated content elsewhere in the graph that a relocated,
			// disconnected selection could otherwise land on top of.
			UBlueprintToolset::CreateNode(Graph, TEXT("KismetSystemLibrary.PrintString"), FIntPoint::ZeroValue);

			UEdGraphNode* NodeA = UBlueprintToolset::CreateNode(Graph, TEXT("KismetSystemLibrary.PrintString"), FIntPoint(3000, 3000));
			UEdGraphNode* NodeB = UBlueprintToolset::CreateNode(Graph, TEXT("KismetSystemLibrary.PrintString"), FIntPoint(3000, 3000));
			UBlueprintToolset::ConnectPins(NodeInfo(NodeA).OutputPins[0].PinId, NodeInfo(NodeB).InputPins[0].PinId);
			const FIntPoint OriginalPos = NodeInfo(NodeA).Position;

			UBlueprintToolset::ArrangeNodes(Graph, { NodeA, NodeB });

			TestEqual(TEXT("Reference node keeps its original position"), NodeInfo(NodeA).Position, OriginalPos);
			using namespace UE::EditorToolset;
			const FIntPoint PosA = NodeInfo(NodeA).Position;
			const FIntPoint PosB = NodeInfo(NodeB).Position;
			const bool bSeparated = FMath::Abs(PosA.X - PosB.X) >= LayeredLayout::HorizontalGap
				|| FMath::Abs(PosA.Y - PosB.Y) >= LayeredLayout::VerticalGap;
			TestTrue(TEXT("Chain members are still separated from each other"), bSeparated);
		});

		It(TEXT("rebuilds a comment box to fit its members after arranging"), [this]()
		{
			UBlueprint* Blueprint = CreateActorBlueprint();
			UEdGraph* Graph = EventGraph(Blueprint);
			UEdGraphNode* NodeA = UBlueprintToolset::CreateNode(Graph, TEXT("KismetSystemLibrary.PrintString"), FIntPoint::ZeroValue);
			UEdGraphNode* NodeB = UBlueprintToolset::CreateNode(Graph, TEXT("KismetSystemLibrary.PrintString"), FIntPoint::ZeroValue);
			UBlueprintToolset::ConnectPins(NodeInfo(NodeA).OutputPins[0].PinId, NodeInfo(NodeB).InputPins[0].PinId);

			TArray<UEdGraphNode*> Members { NodeA, NodeB };
			UEdGraphNode_Comment* Box = UBlueprintToolset::AddCommentBox(Graph, TEXT("Group"), Members, {}, 50);
			TestNotNull(TEXT("Box created"), Box);

			// Scramble the members so arrange has real work to do.
			UBlueprintToolset::SetNodePosition(NodeA, FIntPoint(500, 500));
			UBlueprintToolset::SetNodePosition(NodeB, FIntPoint(-300, 900));

			UBlueprintToolset::ArrangeNodes(Graph, Members);

			// Arranging rebuilds the box (a fresh widget adopts the new bounds), so fetch the
			// current one rather than the now-removed original.
			TArray<UEdGraphNode_Comment*> Boxes = UBlueprintToolset::ListCommentBoxes(Graph);
			TestEqual(TEXT("Box still exists"), Boxes.Num(), 1);
			TArray<UEdGraphNode*> Contained = UBlueprintToolset::GetNodesInCommentBox(Boxes[0]);
			TestTrue(TEXT("Contains A"), Contained.Contains(NodeA));
			TestTrue(TEXT("Contains B"), Contained.Contains(NodeB));
		});
	});

	// -------------------------------------------------------------------------
	// Node notes
	// -------------------------------------------------------------------------

	Describe(TEXT("Node notes"), [this]()
	{
		It(TEXT("get/set node note round-trips, and empty clears it"), [this]()
		{
			UBlueprint* Blueprint = CreateActorBlueprint();
			UEdGraph* Graph = EventGraph(Blueprint);
			UEdGraphNode* Node = UBlueprintToolset::CreateNode(Graph, TEXT("KismetSystemLibrary.PrintString"), FIntPoint::ZeroValue);
			TestEqual(TEXT("Empty initially"), UBlueprintToolset::GetNodeNote(Node), FString());
			UBlueprintToolset::SetNodeNote(Node, TEXT("My annotation"));
			TestEqual(TEXT("Round trips"), UBlueprintToolset::GetNodeNote(Node), FString(TEXT("My annotation")));
			UBlueprintToolset::SetNodeNote(Node, TEXT(""));
			TestEqual(TEXT("Cleared"), UBlueprintToolset::GetNodeNote(Node), FString());
		});

		It(TEXT("get/set node note pinned round-trips"), [this]()
		{
			UBlueprint* Blueprint = CreateActorBlueprint();
			UEdGraph* Graph = EventGraph(Blueprint);
			UEdGraphNode* Node = UBlueprintToolset::CreateNode(Graph, TEXT("KismetSystemLibrary.PrintString"), FIntPoint::ZeroValue);
			UBlueprintToolset::SetNodeNote(Node, TEXT("Pinned note"));
			TestFalse(TEXT("Not pinned initially"), UBlueprintToolset::IsNodeNotePinned(Node));
			UBlueprintToolset::SetNodeNotePinned(Node, true);
			TestTrue(TEXT("Pinned"), UBlueprintToolset::IsNodeNotePinned(Node));
			UBlueprintToolset::SetNodeNotePinned(Node, false);
			TestFalse(TEXT("Unpinned"), UBlueprintToolset::IsNodeNotePinned(Node));
		});

		It(TEXT("the note verbs reject a comment box, naming it and pointing at the right verb, without touching its label"), [this]()
		{
			UBlueprint* Blueprint = CreateActorBlueprint();
			UEdGraph* Graph = EventGraph(Blueprint);
			UEdGraphNode_Comment* Comment = UBlueprintToolset::AddCommentBox(Graph, TEXT("Keep Me"), {}, FBox2D(FVector2D(0, 0), FVector2D(400, 200)), 50);

			FString Message = CaptureError([&]() { UBlueprintToolset::SetNodeNote(Comment, TEXT("Clobbered")); });
			TestTrue(TEXT("Names the box"), Message.Contains(TEXT("Keep Me")));
			TestTrue(TEXT("Points at set_comment_box_text"), Message.Contains(TEXT("set_comment_box_text")));
			TestEqual(TEXT("Label untouched"), UBlueprintToolset::GetCommentBoxText(Comment), FString(TEXT("Keep Me")));

			Message = CaptureError([&]() { UBlueprintToolset::GetNodeNote(Comment); });
			TestTrue(TEXT("Points at get_comment_box_text"), Message.Contains(TEXT("get_comment_box_text")));

			Message = CaptureError([&]() { UBlueprintToolset::IsNodeNotePinned(Comment); });
			TestTrue(TEXT("No note bubble (get pinned)"), Message.Contains(TEXT("no note bubble")));
			Message = CaptureError([&]() { UBlueprintToolset::SetNodeNotePinned(Comment, true); });
			TestTrue(TEXT("No note bubble (set pinned)"), Message.Contains(TEXT("no note bubble")));
		});

		It(TEXT("the comment-box guard leaves a normal K2 node's note path alone"), [this]()
		{
			UBlueprint* Blueprint = CreateActorBlueprint();
			UEdGraph* Graph = EventGraph(Blueprint);
			UEdGraphNode* Node = UBlueprintToolset::CreateNode(Graph, TEXT("KismetSystemLibrary.PrintString"), FIntPoint::ZeroValue);
			UBlueprintToolset::SetNodeNote(Node, TEXT("Still fine"));
			TestEqual(TEXT("Round trips"), UBlueprintToolset::GetNodeNote(Node), FString(TEXT("Still fine")));
			UBlueprintToolset::SetNodeNotePinned(Node, true);
			TestTrue(TEXT("Pinned"), UBlueprintToolset::IsNodeNotePinned(Node));
		});
	});

	// -------------------------------------------------------------------------
	// Component events
	// -------------------------------------------------------------------------

	Describe(TEXT("Component events"), [this]()
	{
		It(TEXT("lists a component's bindable delegate events"), [this]()
		{
			UBlueprint* Blueprint = CreateActorBlueprint();
			USphereComponent* Sphere = AddSphereComponent(Blueprint);
			TArray<FString> Events = UBlueprintToolset::ListComponentEvents(Sphere);
			TestTrue(TEXT("Non-empty"), Events.Num() > 0);
			TestTrue(TEXT("Has OnComponentBeginOverlap"), Events.Contains(TEXT("OnComponentBeginOverlap")));
			TestTrue(TEXT("Has OnComponentEndOverlap"), Events.Contains(TEXT("OnComponentEndOverlap")));
			TestTrue(TEXT("Has OnComponentHit"), Events.Contains(TEXT("OnComponentHit")));
		});

		It(TEXT("add_component_bound_event creates a node in the event graph, idempotently"), [this]()
		{
			UBlueprint* Blueprint = CreateActorBlueprint();
			USphereComponent* Sphere = AddSphereComponent(Blueprint);
			UEdGraph* Graph = EventGraph(Blueprint);
			UEdGraphNode* First = UBlueprintToolset::AddComponentBoundEvent(Sphere, TEXT("OnComponentBeginOverlap"), Graph);
			TestNotNull(TEXT("Created"), First);
			TestTrue(TEXT("Findable"), UBlueprintToolset::FindNodes(Graph).Contains(First));
			UEdGraphNode* Second = UBlueprintToolset::AddComponentBoundEvent(Sphere, TEXT("OnComponentBeginOverlap"), Graph);
			TestEqual(TEXT("Idempotent"), First, Second);
		});
	});

	// -------------------------------------------------------------------------
	// Parent class / interfaces
	// -------------------------------------------------------------------------

	Describe(TEXT("GetParent/SetParent"), [this]()
	{
		It(TEXT("GetParent reports the Blueprint's parent class"), [this]()
		{
			UBlueprint* Blueprint = CreateActorBlueprint();
			TestEqual(TEXT("Actor"), UBlueprintToolset::GetParent(Blueprint), (UClass*)AActor::StaticClass());
		});

		It(TEXT("SetParent reparents within the type family; rejects out-of-family or null"), [this]()
		{
			UBlueprint* Blueprint = CreateActorBlueprint();
			UBlueprintToolset::SetParent(Blueprint, APawn::StaticClass());
			TestEqual(TEXT("Reparented to Pawn"), UBlueprintToolset::GetParent(Blueprint), (UClass*)APawn::StaticClass());
			UBlueprintToolset::SetParent(Blueprint, AStaticMeshActor::StaticClass());
			TestEqual(TEXT("Reparented to sibling Actor subclass"), UBlueprintToolset::GetParent(Blueprint), (UClass*)AStaticMeshActor::StaticClass());

			FString Error = CaptureError([&]() { UBlueprintToolset::SetParent(Blueprint, nullptr); });
			TestFalse(TEXT("Null raises"), Error.IsEmpty());
			Error = CaptureError([&]() { UBlueprintToolset::SetParent(Blueprint, UObject::StaticClass()); });
			TestFalse(TEXT("Out of family raises"), Error.IsEmpty());
			// A Component is a distinct kind of out-of-family violation from bare UObject: it's a
			// real, concrete class family, just not an Actor's.
			Error = CaptureError([&]() { UBlueprintToolset::SetParent(Blueprint, UActorComponent::StaticClass()); });
			TestFalse(TEXT("Component class raises"), Error.IsEmpty());
			TestEqual(TEXT("Still the sibling class"), UBlueprintToolset::GetParent(Blueprint), (UClass*)AStaticMeshActor::StaticClass());
		});
	});

	Describe(TEXT("Interfaces"), [this]()
	{
		It(TEXT("adds (idempotently), lists, and removes an interface"), [this]()
		{
			UBlueprint* Blueprint = CreateActorBlueprint();
			UBlueprint* Interface = CreateInterfaceBlueprint(TEXT("MyInterface"));
			UClass* InterfaceClass = Interface->GeneratedClass;
			TestFalse(TEXT("Not implemented yet"), UBlueprintToolset::ListInterfaces(Blueprint, false).Contains(InterfaceClass));
			UBlueprintToolset::AddInterface(Blueprint, InterfaceClass);
			UBlueprintToolset::CompileBlueprint(Blueprint, false);
			TestTrue(TEXT("Now implemented"), UBlueprintToolset::ListInterfaces(Blueprint, false).Contains(InterfaceClass));
			// Idempotent: adding again is a no-op, not a duplicate.
			UBlueprintToolset::AddInterface(Blueprint, InterfaceClass);
			UBlueprintToolset::CompileBlueprint(Blueprint, false);
			TestEqual(TEXT("Still one entry"), UBlueprintToolset::ListInterfaces(Blueprint, false).Num(), 1);
			UBlueprintToolset::RemoveInterface(Blueprint, InterfaceClass, false);
			UBlueprintToolset::CompileBlueprint(Blueprint, false);
			TestFalse(TEXT("Removed"), UBlueprintToolset::ListInterfaces(Blueprint, false).Contains(InterfaceClass));
		});

		It(TEXT("a function-shape interface member becomes an implementable function graph"), [this]()
		{
			UBlueprint* Blueprint = CreateActorBlueprint();
			UBlueprint* Interface = CreateInterfaceBlueprint(TEXT("MyFuncInterface"));
			UEdGraph* IfaceGraph = UBlueprintToolset::AddFunctionGraph(Interface, TEXT("GetValue"), {});
			UBlueprintToolset::AddFunctionParam(IfaceGraph, TEXT("Value"), TEXT("int"), false, {});
			UBlueprintToolset::CompileBlueprint(Interface, false);
			UBlueprintToolset::AddInterface(Blueprint, Interface->GeneratedClass);
			UBlueprintToolset::CompileBlueprint(Blueprint, false);
			bool bFound = false;
			for (const FBlueprintFunctionInfo& F : UBlueprintToolset::ListFunctions(Blueprint)) { bFound |= (F.Name.ToString() == TEXT("GetValue")); }
			TestTrue(TEXT("Function surfaced"), bFound);
			bool bGraphFound = false;
			for (UEdGraph* G : UBlueprintToolset::ListGraphs(Blueprint)) { bGraphFound |= (G->GetName() == TEXT("GetValue")); }
			TestTrue(TEXT("Graph surfaced"), bGraphFound);
		});

		It(TEXT("remove_interface can preserve or delete the implemented function graphs"), [this]()
		{
			UBlueprint* Blueprint = CreateActorBlueprint();
			UBlueprint* Interface = CreateInterfaceBlueprint(TEXT("MyKeepInterface"));
			UEdGraph* IfaceGraph = UBlueprintToolset::AddFunctionGraph(Interface, TEXT("DoThing"), {});
			UBlueprintToolset::AddFunctionParam(IfaceGraph, TEXT("Out"), TEXT("int"), false, {});
			UBlueprintToolset::CompileBlueprint(Interface, false);
			UBlueprintToolset::AddInterface(Blueprint, Interface->GeneratedClass);
			UBlueprintToolset::CompileBlueprint(Blueprint, false);
			UBlueprintToolset::RemoveInterface(Blueprint, Interface->GeneratedClass, true);
			UBlueprintToolset::CompileBlueprint(Blueprint, false);
			bool bGraphFound = false;
			for (UEdGraph* G : UBlueprintToolset::ListGraphs(Blueprint)) { bGraphFound |= (G->GetName() == TEXT("DoThing")); }
			TestTrue(TEXT("Preserved"), bGraphFound);

			UBlueprint* Blueprint2 = CreateActorBlueprint();
			UBlueprint* Interface2 = CreateInterfaceBlueprint(TEXT("MyDropInterface"));
			UEdGraph* IfaceGraph2 = UBlueprintToolset::AddFunctionGraph(Interface2, TEXT("DoThing"), {});
			UBlueprintToolset::AddFunctionParam(IfaceGraph2, TEXT("Out"), TEXT("int"), false, {});
			UBlueprintToolset::CompileBlueprint(Interface2, false);
			UBlueprintToolset::AddInterface(Blueprint2, Interface2->GeneratedClass);
			UBlueprintToolset::CompileBlueprint(Blueprint2, false);
			UBlueprintToolset::RemoveInterface(Blueprint2, Interface2->GeneratedClass, false);
			UBlueprintToolset::CompileBlueprint(Blueprint2, false);
			bool bGraphFound2 = false;
			for (UEdGraph* G : UBlueprintToolset::ListGraphs(Blueprint2)) { bGraphFound2 |= (G->GetName() == TEXT("DoThing")); }
			TestFalse(TEXT("Deleted by default"), bGraphFound2);
		});

		It(TEXT("list_interfaces(include_inherited) reports an interface implemented by a parent Blueprint"), [this]()
		{
			UBlueprint* Blueprint = CreateActorBlueprint();
			UBlueprint* Interface = CreateInterfaceBlueprint(TEXT("MyInheritedInterface"));
			UBlueprint* Parent = CreateActorBlueprint(TEXT("ParentBP"));
			UBlueprintToolset::AddInterface(Parent, Interface->GeneratedClass);
			UBlueprintToolset::CompileBlueprint(Parent, false);
			UBlueprintToolset::SetParent(Blueprint, Parent->GeneratedClass);
			UBlueprintToolset::CompileBlueprint(Blueprint, false);
			TestFalse(TEXT("Not in own list"), UBlueprintToolset::ListInterfaces(Blueprint, false).Contains(Interface->GeneratedClass));
			TestTrue(TEXT("In inherited list"), UBlueprintToolset::ListInterfaces(Blueprint, true).Contains(Interface->GeneratedClass));
		});

		It(TEXT("add_interface rejects a non-interface class; remove_interface raises when not implemented"), [this]()
		{
			UBlueprint* Blueprint = CreateActorBlueprint();
			FString Error = CaptureError([&]() { UBlueprintToolset::AddInterface(Blueprint, AActor::StaticClass()); });
			TestFalse(TEXT("Raises"), Error.IsEmpty());
			UBlueprint* Interface = CreateInterfaceBlueprint(TEXT("MyUnusedInterface"));
			Error = CaptureError([&]() { UBlueprintToolset::RemoveInterface(Blueprint, Interface->GeneratedClass, false); });
			TestFalse(TEXT("Raises"), Error.IsEmpty());
		});
	});

	// -------------------------------------------------------------------------
	// Variables
	// -------------------------------------------------------------------------

	Describe(TEXT("Variables: add/list/remove/metadata"), [this]()
	{
		It(TEXT("adds member variables of various types, with tooltip and category"), [this]()
		{
			UBlueprint* Blueprint = CreateActorBlueprint();
			for (const TCHAR* TypeName : {TEXT("bool"), TEXT("int"), TEXT("float"), TEXT("string"), TEXT("Vector")})
			{
				UBlueprintToolset::AddVariable(Blueprint, FString(TEXT("My")) + TypeName, TypeName, {});
			}
			UBlueprintToolset::CompileBlueprint(Blueprint, false);
			UObject* Cdo = Blueprint->GeneratedClass->GetDefaultObject();
			TestNotNull(TEXT("Compiled"), Cdo);

			FBlueprintAddVariableOptions Options;
			Options.Tooltip = FString(TEXT("Widget count."));
			Options.Category = FString(TEXT("Stats"));
			UBlueprintToolset::AddVariable(Blueprint, TEXT("AnnotatedInt"), TEXT("int"), Options);
			TestEqual(TEXT("Tooltip"), UBlueprintToolset::GetVariableTooltip(Blueprint, TEXT("AnnotatedInt"), nullptr), FString(TEXT("Widget count.")));
			TestEqual(TEXT("Category"), UBlueprintToolset::GetVariableCategory(Blueprint, TEXT("AnnotatedInt"), nullptr), FString(TEXT("Stats")));
		});

		It(TEXT("adds struct member and local variables, with tooltip/category, invalidating the node-type cache"), [this]()
		{
			UBlueprint* Blueprint = CreateActorBlueprint();
			UEdGraph* Graph = EventGraph(Blueprint);
			UBlueprintToolset::FindNodeTypes(Graph, FString(), {}); // populate cache
			FBlueprintAddVariableOptions Options;
			Options.Tooltip = FString(TEXT("Last hit result."));
			Options.Category = FString(TEXT("Combat"));
			UBlueprintToolset::AddStructVariable(Blueprint, TEXT("MyHitResult"), TBaseStructure<FHitResult>::Get(), Options);
			UBlueprintToolset::CompileBlueprint(Blueprint, false);
			TestEqual(TEXT("Tooltip"), UBlueprintToolset::GetVariableTooltip(Blueprint, TEXT("MyHitResult"), nullptr), FString(TEXT("Last hit result.")));
			TestEqual(TEXT("Category"), UBlueprintToolset::GetVariableCategory(Blueprint, TEXT("MyHitResult"), nullptr), FString(TEXT("Combat")));

			UEdGraph* FuncGraph = UBlueprintToolset::AddFunctionGraph(Blueprint, TEXT("MyFunction"), {});
			FBlueprintAddVariableOptions LocalOptions;
			LocalOptions.Graph = TObjectPtr<UEdGraph>(FuncGraph);
			UBlueprintToolset::AddStructVariable(Blueprint, TEXT("LocalHitResult"), TBaseStructure<FHitResult>::Get(), LocalOptions);
			bool bFound = false;
			for (const FBlueprintVariableInfo& V : UBlueprintToolset::ListVariables(Blueprint, EBlueprintVariableScope::Local, FuncGraph, false))
			{
				bFound |= (V.Name == TEXT("LocalHitResult"));
			}
			TestTrue(TEXT("Local struct variable listed"), bFound);
		});

		It(TEXT("adds an object reference member and local variable"), [this]()
		{
			UBlueprint* Blueprint = CreateActorBlueprint();
			FBlueprintAddVariableOptions Options;
			Options.Tooltip = FString(TEXT("Target actor reference."));
			Options.Category = FString(TEXT("References"));
			UBlueprintToolset::AddObjectVariable(Blueprint, TEXT("MyActor"), AActor::StaticClass(), Options);
			UBlueprintToolset::CompileBlueprint(Blueprint, false);
			TestEqual(TEXT("Tooltip"), UBlueprintToolset::GetVariableTooltip(Blueprint, TEXT("MyActor"), nullptr), FString(TEXT("Target actor reference.")));

			UEdGraph* FuncGraph = UBlueprintToolset::AddFunctionGraph(Blueprint, TEXT("MyFunction"), {});
			FBlueprintAddVariableOptions LocalOptions;
			LocalOptions.Graph = TObjectPtr<UEdGraph>(FuncGraph);
			UBlueprintToolset::AddObjectVariable(Blueprint, TEXT("LocalActor"), AActor::StaticClass(), LocalOptions);
			bool bFound = false;
			for (const FBlueprintVariableInfo& V : UBlueprintToolset::ListVariables(Blueprint, EBlueprintVariableScope::Local, FuncGraph, false))
			{
				bFound |= (V.Name == TEXT("LocalActor"));
			}
			TestTrue(TEXT("Local object variable listed"), bFound);
		});

		It(TEXT("re-adding a variable (member, local, or param) with the same name and type is idempotent"), [this]()
		{
			UBlueprint* Blueprint = CreateActorBlueprint();
			UBlueprintToolset::AddStructVariable(Blueprint, TEXT("MyHitResult"), TBaseStructure<FHitResult>::Get(), {});
			UBlueprintToolset::AddStructVariable(Blueprint, TEXT("MyHitResult"), TBaseStructure<FHitResult>::Get(), {});
			int32 Count = 0;
			for (const FBlueprintVariableInfo& V : UBlueprintToolset::ListVariables(Blueprint, {}, nullptr, false)) { Count += (V.Name == TEXT("MyHitResult")); }
			TestEqual(TEXT("Exactly one"), Count, 1);

			UEdGraph* FuncGraph = UBlueprintToolset::AddFunctionGraph(Blueprint, TEXT("MyFunction"), {});
			FBlueprintAddVariableOptions LocalOptions; LocalOptions.Graph = TObjectPtr<UEdGraph>(FuncGraph);
			UBlueprintToolset::AddStructVariable(Blueprint, TEXT("LocalHit"), TBaseStructure<FHitResult>::Get(), LocalOptions);
			UBlueprintToolset::AddStructVariable(Blueprint, TEXT("LocalHit"), TBaseStructure<FHitResult>::Get(), LocalOptions);
			Count = 0;
			for (const FBlueprintVariableInfo& V : UBlueprintToolset::ListVariables(Blueprint, EBlueprintVariableScope::Local, FuncGraph, false)) { Count += (V.Name == TEXT("LocalHit")); }
			TestEqual(TEXT("Exactly one local"), Count, 1);
		});

		It(TEXT("a variable name conflict with a different type raises, naming both types"), [this]()
		{
			UBlueprint* Blueprint = CreateActorBlueprint();
			UBlueprintToolset::AddStructVariable(Blueprint, TEXT("MyHitResult"), TBaseStructure<FHitResult>::Get(), {});
			const FString Error = CaptureError([&]() { UBlueprintToolset::AddVariable(Blueprint, TEXT("MyHitResult"), TEXT("int"), {}); });
			TestTrue(TEXT("Names variable"), Error.Contains(TEXT("MyHitResult")));
			TestTrue(TEXT("Names existing type"), Error.Contains(TEXT("already exists as HitResult")));
			TestFalse(TEXT("Not the multi-kb field schema"), Error.Contains(TEXT("faceIndex")));
		});

		It(TEXT("set_variable_instance_editable toggles without raising"), [this]()
		{
			UBlueprint* Blueprint = CreateActorBlueprint();
			UBlueprintToolset::AddVariable(Blueprint, TEXT("MyInt"), TEXT("int"), {});
			UBlueprintToolset::SetVariableInstanceEditable(Blueprint, TEXT("MyInt"), true);
			UBlueprintToolset::SetVariableInstanceEditable(Blueprint, TEXT("MyInt"), false);
		});

		It(TEXT("variable read-only round-trips, gates writability, can be set on creation, and rejects locals and missing names"), [this]()
		{
			UBlueprint* Blueprint = CreateActorBlueprint();
			auto IsWritable = [this, Blueprint](const TCHAR* Name)
			{
				for (const FBlueprintVariableInfo& V : UBlueprintToolset::ListVariables(Blueprint, {}, nullptr, false))
				{
					if (V.Name == Name)
					{
						return V.bWritable;
					}
				}
				AddError(FString::Printf(TEXT("Variable %s not listed"), Name));
				return false;
			};

			UBlueprintToolset::AddVariable(Blueprint, TEXT("MyInt"), TEXT("int"), {});
			TestFalse(TEXT("Not read-only by default"), UBlueprintToolset::GetVariableReadOnly(Blueprint, TEXT("MyInt")));
			TestTrue(TEXT("Writable by default"), IsWritable(TEXT("MyInt")));

			UBlueprintToolset::SetVariableReadOnly(Blueprint, TEXT("MyInt"), true);
			UBlueprintToolset::CompileBlueprint(Blueprint, false);
			TestTrue(TEXT("Read-only after set"), UBlueprintToolset::GetVariableReadOnly(Blueprint, TEXT("MyInt")));
			TestFalse(TEXT("Not writable once read-only"), IsWritable(TEXT("MyInt")));

			UBlueprintToolset::SetVariableReadOnly(Blueprint, TEXT("MyInt"), false);
			UBlueprintToolset::CompileBlueprint(Blueprint, false);
			TestFalse(TEXT("Not read-only after clear"), UBlueprintToolset::GetVariableReadOnly(Blueprint, TEXT("MyInt")));
			TestTrue(TEXT("Writable again after clear"), IsWritable(TEXT("MyInt")));

			// FindNodeTypes is cached; toggling the flag must refresh whether a setter is offered.
			UEdGraph* Graph = EventGraph(Blueprint);
			auto HasSetter = [Graph]()
			{
				for (const FString& TypeId : UBlueprintToolset::FindNodeTypes(Graph, TEXT("MyInt"), {}))
				{
					// Only the self-scoped entry; the action database does not drop the class-qualified
					// "Class|..." setter for a read-only variable, whatever the cache does.
					if (TypeId.StartsWith(TEXT("Variables|Default|Set")))
					{
						return true;
					}
				}
				return false;
			};
			TestTrue(TEXT("Setter offered while writable (primes cache)"), HasSetter());
			UBlueprintToolset::SetVariableReadOnly(Blueprint, TEXT("MyInt"), true);
			TestFalse(TEXT("Setter no longer offered once read-only"), HasSetter());
			UBlueprintToolset::SetVariableReadOnly(Blueprint, TEXT("MyInt"), false);
			TestTrue(TEXT("Setter offered again after clear"), HasSetter());

			FBlueprintAddVariableOptions ReadOnlyOptions;
			ReadOnlyOptions.bReadOnly = true;
			UBlueprintToolset::AddVariable(Blueprint, TEXT("ConstInt"), TEXT("int"), ReadOnlyOptions);
			UBlueprintToolset::CompileBlueprint(Blueprint, false);
			TestTrue(TEXT("Created read-only"), UBlueprintToolset::GetVariableReadOnly(Blueprint, TEXT("ConstInt")));
			TestFalse(TEXT("Created read-only is not writable"), IsWritable(TEXT("ConstInt")));

			UEdGraph* FuncGraph = UBlueprintToolset::AddFunctionGraph(Blueprint, TEXT("MyFunction"), {});
			FBlueprintAddVariableOptions LocalReadOnlyOptions;
			LocalReadOnlyOptions.Graph = TObjectPtr<UEdGraph>(FuncGraph);
			LocalReadOnlyOptions.bReadOnly = true;
			FString Error = CaptureError([Blueprint, &LocalReadOnlyOptions]()
			{
				UBlueprintToolset::AddVariable(Blueprint, TEXT("LocalConst"), TEXT("int"), LocalReadOnlyOptions);
			});
			TestFalse(TEXT("Read-only local raises"), Error.IsEmpty());
			for (const FBlueprintVariableInfo& V : UBlueprintToolset::ListVariables(Blueprint, EBlueprintVariableScope::Local, FuncGraph, false))
			{
				TestNotEqual(TEXT("Rejected local was not added"), V.Name, FString(TEXT("LocalConst")));
			}

			Error = CaptureError([Blueprint]()
			{
				UBlueprintToolset::SetVariableReadOnly(Blueprint, TEXT("DoesNotExist"), true);
			});
			TestFalse(TEXT("Set on missing name raises"), Error.IsEmpty());
			Error = CaptureError([Blueprint]()
			{
				UBlueprintToolset::GetVariableReadOnly(Blueprint, TEXT("DoesNotExist"));
			});
			TestFalse(TEXT("Get on missing name raises"), Error.IsEmpty());
		});

		It(TEXT("variable replication round-trips, RepNotify creates OnRep_, missing name raises"), [this]()
		{
			UBlueprint* Blueprint = CreateActorBlueprint();
			UBlueprintToolset::AddVariable(Blueprint, TEXT("MyInt"), TEXT("int"), {});
			TestEqual(TEXT("None by default"), UBlueprintToolset::GetVariableReplication(Blueprint, TEXT("MyInt")), EBlueprintVariableReplication::None);
			UBlueprintToolset::SetVariableReplication(Blueprint, TEXT("MyInt"), EBlueprintVariableReplication::Replicated);
			TestEqual(TEXT("Replicated"), UBlueprintToolset::GetVariableReplication(Blueprint, TEXT("MyInt")), EBlueprintVariableReplication::Replicated);
			UBlueprintToolset::SetVariableReplication(Blueprint, TEXT("MyInt"), EBlueprintVariableReplication::None);
			TestEqual(TEXT("Back to none"), UBlueprintToolset::GetVariableReplication(Blueprint, TEXT("MyInt")), EBlueprintVariableReplication::None);

			UBlueprintToolset::SetVariableReplication(Blueprint, TEXT("MyInt"), EBlueprintVariableReplication::RepNotify);
			TestEqual(TEXT("RepNotify"), UBlueprintToolset::GetVariableReplication(Blueprint, TEXT("MyInt")), EBlueprintVariableReplication::RepNotify);
			bool bHasOnRep = false;
			for (UEdGraph* G : UBlueprintToolset::ListGraphs(Blueprint)) { bHasOnRep |= (G->GetName() == TEXT("OnRep_MyInt")); }
			TestTrue(TEXT("OnRep_ graph created"), bHasOnRep);

			FString Error = CaptureError([&]() { UBlueprintToolset::SetVariableReplication(Blueprint, TEXT("DoesNotExist"), EBlueprintVariableReplication::Replicated); });
			TestFalse(TEXT("Set on missing raises"), Error.IsEmpty());
			Error = CaptureError([&]() { UBlueprintToolset::GetVariableReplication(Blueprint, TEXT("DoesNotExist")); });
			TestFalse(TEXT("Get on missing raises"), Error.IsEmpty());
		});

		It(TEXT("tooltip and category round-trip for member and local variables; missing name raises"), [this]()
		{
			UBlueprint* Blueprint = CreateActorBlueprint();
			UBlueprintToolset::AddVariable(Blueprint, TEXT("MyInt"), TEXT("int"), {});
			TestEqual(TEXT("Empty tooltip"), UBlueprintToolset::GetVariableTooltip(Blueprint, TEXT("MyInt"), nullptr), FString());
			UBlueprintToolset::SetVariableTooltip(Blueprint, TEXT("MyInt"), TEXT("How many widgets are stocked."), nullptr);
			TestEqual(TEXT("Round trips"), UBlueprintToolset::GetVariableTooltip(Blueprint, TEXT("MyInt"), nullptr), FString(TEXT("How many widgets are stocked.")));
			UBlueprintToolset::SetVariableTooltip(Blueprint, TEXT("MyInt"), TEXT(""), nullptr);
			TestEqual(TEXT("Cleared"), UBlueprintToolset::GetVariableTooltip(Blueprint, TEXT("MyInt"), nullptr), FString());

			UBlueprintToolset::SetVariableCategory(Blueprint, TEXT("MyInt"), TEXT("Stats"), nullptr);
			TestEqual(TEXT("Category set"), UBlueprintToolset::GetVariableCategory(Blueprint, TEXT("MyInt"), nullptr), FString(TEXT("Stats")));

			UEdGraph* FuncGraph = UBlueprintToolset::AddFunctionGraph(Blueprint, TEXT("MyFunction"), {});
			UBlueprintToolset::AddVariable(Blueprint, TEXT("LocalInt"), TEXT("int"), [&] { FBlueprintAddVariableOptions O; O.Graph = TObjectPtr<UEdGraph>(FuncGraph); return O; }());
			UBlueprintToolset::SetVariableTooltip(Blueprint, TEXT("LocalInt"), TEXT("A local counter."), FuncGraph);
			TestEqual(TEXT("Local tooltip"), UBlueprintToolset::GetVariableTooltip(Blueprint, TEXT("LocalInt"), FuncGraph), FString(TEXT("A local counter.")));
			UBlueprintToolset::SetVariableCategory(Blueprint, TEXT("LocalInt"), TEXT("Counters"), FuncGraph);
			TestEqual(TEXT("Local category"), UBlueprintToolset::GetVariableCategory(Blueprint, TEXT("LocalInt"), FuncGraph), FString(TEXT("Counters")));

			FString Error = CaptureError([&]() { UBlueprintToolset::SetVariableTooltip(Blueprint, TEXT("DoesNotExist"), TEXT("oops"), nullptr); });
			TestFalse(TEXT("Set tooltip on missing raises"), Error.IsEmpty());
			Error = CaptureError([&]() { UBlueprintToolset::GetVariableCategory(Blueprint, TEXT("DoesNotExist"), nullptr); });
			TestFalse(TEXT("Get category on missing raises"), Error.IsEmpty());
		});

		It(TEXT("an invalid (non-function) graph on a variable-scoped tool raises only the real error, not a second misleading one"), [this]()
		{
			// Regression test for a dispatch-helper bug: VariableNames used to return a plain empty
			// array both when a scope genuinely has no variables and when FunctionGraphEditor already
			// raised for an invalid Graph - indistinguishable to AssertVariableExists/VariableCollision,
			// which then built a second, wrong error on top of the real one. The event graph is a
			// convenient invalid (non-function) Graph: it has no K2Node_FunctionEntry.
			UBlueprint* Blueprint = CreateActorBlueprint();
			UEdGraph* Graph = EventGraph(Blueprint);

			// AssertVariableExists path (Get/SetVariableTooltip, Get/SetVariableCategory).
			FString Error = CaptureError([&]() { UBlueprintToolset::GetVariableTooltip(Blueprint, TEXT("Anything"), Graph); });
			TestTrue(TEXT("Raises the real 'not a function graph' error"), Error.Contains(TEXT("is not a function graph")));
			TestFalse(TEXT("Does not also claim the variable was not found"), Error.Contains(TEXT("not found")));
			TestFalse(TEXT("Only one error is raised, not a second one piled on top"), Error.Contains(TEXT("\n")));

			Error = CaptureError([&]() { UBlueprintToolset::SetVariableTooltip(Blueprint, TEXT("Anything"), TEXT("oops"), Graph); });
			TestTrue(TEXT("Raises the real 'not a function graph' error"), Error.Contains(TEXT("is not a function graph")));
			TestFalse(TEXT("Does not also claim the variable was not found"), Error.Contains(TEXT("not found")));
			TestFalse(TEXT("Only one error is raised, not a second one piled on top"), Error.Contains(TEXT("\n")));

			// VariableCollision path (the AddVariable family, via AddVariableWithType).
			Error = CaptureError([&]() {
				FBlueprintAddVariableOptions Options;
				Options.Graph = TObjectPtr<UEdGraph>(Graph);
				UBlueprintToolset::AddVariable(Blueprint, TEXT("NewVar"), TEXT("int"), Options);
			});
			TestTrue(TEXT("Raises the real 'not a function graph' error"), Error.Contains(TEXT("is not a function graph")));
			TestFalse(TEXT("Does not also fail to add the local variable a second time"), Error.Contains(TEXT("Failed to add local variable")));
			TestFalse(TEXT("Only one error is raised, not a duplicate"), Error.Contains(TEXT("\n")));
		});

		It(TEXT("removes member and local variables, raising for a missing name or non-function graph"), [this]()
		{
			UBlueprint* Blueprint = CreateActorBlueprint();
			UEdGraph* Graph = EventGraph(Blueprint);
			UBlueprintToolset::FindNodeTypes(Graph, FString(), {}); // populate cache
			UBlueprintToolset::AddVariable(Blueprint, TEXT("ToRemove"), TEXT("int"), {});
			UBlueprintToolset::RemoveVariable(Blueprint, TEXT("ToRemove"), nullptr);
			bool bFound = false;
			for (const FBlueprintVariableInfo& V : UBlueprintToolset::ListVariables(Blueprint, {}, nullptr, false)) { bFound |= (V.Name == TEXT("ToRemove")); }
			TestFalse(TEXT("Removed"), bFound);

			FString Error = CaptureError([&]() { UBlueprintToolset::RemoveVariable(Blueprint, TEXT("DoesNotExist"), nullptr); });
			TestFalse(TEXT("Missing member raises"), Error.IsEmpty());

			UEdGraph* FuncGraph = UBlueprintToolset::AddFunctionGraph(Blueprint, TEXT("MyFunction"), {});
			FBlueprintAddVariableOptions LocalOpt; LocalOpt.Graph = TObjectPtr<UEdGraph>(FuncGraph);
			UBlueprintToolset::AddVariable(Blueprint, TEXT("LocalToRemove"), TEXT("int"), LocalOpt);
			UBlueprintToolset::RemoveVariable(Blueprint, TEXT("LocalToRemove"), FuncGraph);
			bFound = false;
			for (const FBlueprintVariableInfo& V : UBlueprintToolset::ListVariables(Blueprint, EBlueprintVariableScope::Local, FuncGraph, false)) { bFound |= (V.Name == TEXT("LocalToRemove")); }
			TestFalse(TEXT("Local removed"), bFound);
			Error = CaptureError([&]() { UBlueprintToolset::RemoveVariable(Blueprint, TEXT("DoesNotExist"), FuncGraph); });
			TestFalse(TEXT("Missing local raises"), Error.IsEmpty());

			Error = CaptureError([&]() { UBlueprintToolset::AddVariable(Blueprint, TEXT("Local"), TEXT("int"), [&] { FBlueprintAddVariableOptions O; O.Graph = TObjectPtr<UEdGraph>(Graph); return O; }()); });
			TestFalse(TEXT("Add local on event graph raises"), Error.IsEmpty());
			Error = CaptureError([&]() { UBlueprintToolset::ListVariables(Blueprint, EBlueprintVariableScope::Local, Graph, false); });
			TestFalse(TEXT("List local on event graph raises"), Error.IsEmpty());
			Error = CaptureError([&]() { UBlueprintToolset::RemoveVariable(Blueprint, TEXT("Local"), Graph); });
			TestFalse(TEXT("Remove local on event graph raises"), Error.IsEmpty());
		});

		It(TEXT("removes a member variable from a Blueprint with no event graph, such as a Property Interface"), [this]()
		{
			UBlueprint* Blueprint = CreateActorBlueprint();
			Blueprint->UbergraphPages.Reset();
			UBlueprintToolset::AddVariable(Blueprint, TEXT("ToRemove"), TEXT("int"), {});
			FString Error = CaptureError([&]() { UBlueprintToolset::RemoveVariable(Blueprint, TEXT("ToRemove"), nullptr); });
			TestTrue(TEXT("Removed"), Error.IsEmpty() && UBlueprintToolset::ListVariables(Blueprint, {}, nullptr, false).IsEmpty());
			Error = CaptureError([&]() { UBlueprintToolset::RemoveVariable(Blueprint, TEXT("DoesNotExist"), nullptr); });
			TestTrue(TEXT("Missing member raises the not-found error"), Error.Contains(TEXT("not found")));
		});

		It(TEXT("moves a member variable above or below another and keeps its metadata"), [this]()
		{
			UBlueprint* Blueprint = CreateActorBlueprint();
			FBlueprintAddVariableOptions Options;
			Options.Tooltip = FString(TEXT("Kept tooltip."));
			UBlueprintToolset::AddVariable(Blueprint, TEXT("A"), TEXT("int"), {});
			UBlueprintToolset::AddVariable(Blueprint, TEXT("B"), TEXT("int"), {});
			UBlueprintToolset::AddVariable(Blueprint, TEXT("C"), TEXT("int"), Options);
			auto OrderString = [Blueprint]()
			{
				FString Order;
				for (const FBlueprintVariableInfo& V : UBlueprintToolset::ListVariables(Blueprint, {}, nullptr, false))
				{
					Order += V.Name;
				}
				return Order;
			};
			TestEqual(TEXT("Initial order"), OrderString(), FString(TEXT("ABC")));

			UBlueprintToolset::MoveVariable(Blueprint, TEXT("C"), TEXT("A"), true);
			TestEqual(TEXT("C above A"), OrderString(), FString(TEXT("CAB")));
			UBlueprintToolset::MoveVariable(Blueprint, TEXT("C"), TEXT("B"), false);
			TestEqual(TEXT("C below B"), OrderString(), FString(TEXT("ABC")));
			UBlueprintToolset::MoveVariable(Blueprint, TEXT("A"), TEXT("C"), false);
			TestEqual(TEXT("A below C"), OrderString(), FString(TEXT("BCA")));
			TestEqual(TEXT("Tooltip survives the move"), UBlueprintToolset::GetVariableTooltip(Blueprint, TEXT("C"), nullptr), FString(TEXT("Kept tooltip.")));
		});

		It(TEXT("MoveVariable raises for a null Blueprint, the same name, or a missing variable"), [this]()
		{
			UBlueprint* Blueprint = CreateActorBlueprint();
			UBlueprintToolset::AddVariable(Blueprint, TEXT("A"), TEXT("int"), {});
			UBlueprintToolset::AddVariable(Blueprint, TEXT("B"), TEXT("int"), {});

			FString Error = CaptureError([&]() { UBlueprintToolset::MoveVariable(nullptr, TEXT("A"), TEXT("B"), true); });
			TestFalse(TEXT("Null Blueprint raises"), Error.IsEmpty());
			Error = CaptureError([&]() { UBlueprintToolset::MoveVariable(Blueprint, TEXT("A"), TEXT("A"), true); });
			TestFalse(TEXT("Same name raises"), Error.IsEmpty());
			Error = CaptureError([&]() { UBlueprintToolset::MoveVariable(Blueprint, TEXT("Missing"), TEXT("B"), true); });
			TestTrue(TEXT("Missing variable raises not-found"), Error.Contains(TEXT("not found")));
			Error = CaptureError([&]() { UBlueprintToolset::MoveVariable(Blueprint, TEXT("A"), TEXT("Missing"), true); });
			TestTrue(TEXT("Missing anchor raises not-found"), Error.Contains(TEXT("not found")));
		});

		It(TEXT("moves a member variable in a Blueprint with no event graph, such as a Property Interface"), [this]()
		{
			UBlueprint* Blueprint = CreateActorBlueprint();
			Blueprint->UbergraphPages.Reset();
			UBlueprintToolset::AddVariable(Blueprint, TEXT("A"), TEXT("int"), {});
			UBlueprintToolset::AddVariable(Blueprint, TEXT("B"), TEXT("int"), {});
			FString Error = CaptureError([&]() { UBlueprintToolset::MoveVariable(Blueprint, TEXT("B"), TEXT("A"), true); });
			const TArray<FBlueprintVariableInfo> Variables = UBlueprintToolset::ListVariables(Blueprint, {}, nullptr, false);
			TestTrue(TEXT("No error"), Error.IsEmpty());
			TestEqual(TEXT("Two variables"), Variables.Num(), 2);
			if (Variables.Num() == 2)
			{
				TestEqual(TEXT("B is now first"), Variables[0].Name, FString(TEXT("B")));
			}
		});

		It(TEXT("sets and reads the Blueprint description, clears it, and raises for a null Blueprint"), [this]()
		{
			UBlueprint* Blueprint = CreateActorBlueprint();
			TestTrue(TEXT("A new Blueprint has no description"), UBlueprintToolset::GetBlueprintDescription(Blueprint).IsEmpty());

			UBlueprintToolset::SetBlueprintDescription(Blueprint, TEXT("Holds the widget's score fields."));
			TestEqual(TEXT("Round trip"), UBlueprintToolset::GetBlueprintDescription(Blueprint), FString(TEXT("Holds the widget's score fields.")));
			TestEqual(TEXT("Stored on the Blueprint"), Blueprint->BlueprintDescription, FString(TEXT("Holds the widget's score fields.")));

			UBlueprintToolset::SetBlueprintDescription(Blueprint, FString());
			TestTrue(TEXT("Cleared"), UBlueprintToolset::GetBlueprintDescription(Blueprint).IsEmpty());

			FString Error = CaptureError([&]() { UBlueprintToolset::GetBlueprintDescription(nullptr); });
			TestFalse(TEXT("Get on null raises"), Error.IsEmpty());
			Error = CaptureError([&]() { UBlueprintToolset::SetBlueprintDescription(nullptr, TEXT("x")); });
			TestFalse(TEXT("Set on null raises"), Error.IsEmpty());
		});

		It(TEXT("list_variables: member, local, and component scopes; writability; inherited; scope/graph mismatches"), [this]()
		{
			UBlueprint* Blueprint = CreateActorBlueprint();
			UBlueprintToolset::AddVariable(Blueprint, TEXT("MyInt"), TEXT("int"), {});
			UBlueprintToolset::AddVariable(Blueprint, TEXT("MyFloat"), TEXT("float"), {});
			TArray<FBlueprintVariableInfo> Members = UBlueprintToolset::ListVariables(Blueprint, {}, nullptr, false);
			TestEqual(TEXT("Two member variables"), Members.Num(), 2);

			UEdGraph* FuncGraph = UBlueprintToolset::AddFunctionGraph(Blueprint, TEXT("MyFunction"), {});
			FBlueprintAddVariableOptions LocalOpt; LocalOpt.Graph = TObjectPtr<UEdGraph>(FuncGraph);
			UBlueprintToolset::AddVariable(Blueprint, TEXT("LocalInt"), TEXT("int"), LocalOpt);
			UBlueprintToolset::AddVariable(Blueprint, TEXT("LocalFloat"), TEXT("float"), LocalOpt);
			TArray<FBlueprintVariableInfo> Locals = UBlueprintToolset::ListVariables(Blueprint, EBlueprintVariableScope::Local, FuncGraph, false);
			TestEqual(TEXT("Two local variables"), Locals.Num(), 2);
			for (const FBlueprintVariableInfo& V : Locals) { TestTrue(TEXT("Locals always writable"), V.bWritable); }

			// Own member variables and SCS components are writable.
			for (const FBlueprintVariableInfo& V : Members) { TestTrue(TEXT("Own members writable"), V.bWritable); }

			// Inherited: InitialLifeSpan is readable-only, CustomTimeDilation is writable,
			// bNetTemporary and PrimaryActorTick are unexposed entirely.
			TArray<FBlueprintVariableInfo> Inherited = UBlueprintToolset::ListVariables(Blueprint, EBlueprintVariableScope::Member, nullptr, true);
			bool bLifeSpanFound = false, bLifeSpanWritable = true, bDilationFound = false, bDilationWritable = false;
			bool bNetTemporaryFound = false, bTickFound = false;
			for (const FBlueprintVariableInfo& V : Inherited)
			{
				if (V.Name == TEXT("/Script/Engine.Actor.InitialLifeSpan")) { bLifeSpanFound = true; bLifeSpanWritable = V.bWritable; }
				if (V.Name == TEXT("/Script/Engine.Actor.CustomTimeDilation")) { bDilationFound = true; bDilationWritable = V.bWritable; }
				bNetTemporaryFound |= (V.Name == TEXT("/Script/Engine.Actor.bNetTemporary"));
				bTickFound |= (V.Name == TEXT("/Script/Engine.Actor.PrimaryActorTick"));
			}
			TestTrue(TEXT("InitialLifeSpan found"), bLifeSpanFound);
			TestFalse(TEXT("InitialLifeSpan read-only"), bLifeSpanWritable);
			TestTrue(TEXT("CustomTimeDilation found"), bDilationFound);
			TestTrue(TEXT("CustomTimeDilation writable"), bDilationWritable);
			TestFalse(TEXT("bNetTemporary unexposed"), bNetTemporaryFound);
			TestFalse(TEXT("PrimaryActorTick unexposed"), bTickFound);

			// A Character exercises unexposed (ArrowComponent) + read-only (Capsule/Mesh/Movement) components.
			UBlueprint* CharacterBp = CreateTestBlueprint(TEXT("CharList"), ACharacter::StaticClass());
			TArray<FBlueprintVariableInfo> CompInfos = UBlueprintToolset::ListVariables(CharacterBp, EBlueprintVariableScope::Component, nullptr, false);
			bool bArrowFound = false;
			TOptional<bool> CapsuleWritable, MeshWritable, MovementWritable;
			for (const FBlueprintVariableInfo& V : CompInfos)
			{
				bArrowFound |= (V.Name == TEXT("ArrowComponent"));
				if (V.Name == TEXT("CapsuleComponent")) { CapsuleWritable = V.bWritable; }
				if (V.Name == TEXT("Mesh")) { MeshWritable = V.bWritable; }
				if (V.Name == TEXT("CharacterMovement")) { MovementWritable = V.bWritable; }
			}
			TestFalse(TEXT("ArrowComponent not listed"), bArrowFound);
			TestTrue(TEXT("CapsuleComponent listed"), CapsuleWritable.IsSet());
			TestFalse(TEXT("CapsuleComponent read-only"), CapsuleWritable.Get(true));

			// include_inherited only applies to MEMBER scope.
			FString Error = CaptureError([&]() { UBlueprintToolset::ListVariables(Blueprint, EBlueprintVariableScope::Component, nullptr, true); });
			TestFalse(TEXT("Component+include_inherited raises"), Error.IsEmpty());
			Error = CaptureError([&]() { UBlueprintToolset::ListVariables(Blueprint, EBlueprintVariableScope::Local, FuncGraph, true); });
			TestFalse(TEXT("Local+include_inherited raises"), Error.IsEmpty());

			// Scope/graph mismatches.
			Error = CaptureError([&]() { UBlueprintToolset::ListVariables(Blueprint, EBlueprintVariableScope::Local, nullptr, false); });
			TestFalse(TEXT("Local with no graph raises"), Error.IsEmpty());
			Error = CaptureError([&]() { UBlueprintToolset::ListVariables(Blueprint, EBlueprintVariableScope::Member, FuncGraph, false); });
			TestFalse(TEXT("Member with a graph raises"), Error.IsEmpty());
			Error = CaptureError([&]() { UBlueprintToolset::ListVariables(Blueprint, EBlueprintVariableScope::Component, FuncGraph, false); });
			TestFalse(TEXT("Component with a graph raises"), Error.IsEmpty());
		});

		It(TEXT("array/set/map container types on the AddVariable family produce real container-typed properties"), [this]()
		{
			UBlueprint* Blueprint = CreateActorBlueprint();
			FBlueprintAddVariableOptions ArrayOpt; ArrayOpt.ContainerType = EBlueprintContainerType::Array;
			UBlueprintToolset::AddVariable(Blueprint, TEXT("MyIntArray"), TEXT("int"), ArrayOpt);
			UBlueprintToolset::AddStructVariable(Blueprint, TEXT("MyHitArray"), TBaseStructure<FHitResult>::Get(), ArrayOpt);
			UBlueprintToolset::AddObjectVariable(Blueprint, TEXT("MyActorArray"), AActor::StaticClass(), ArrayOpt);

			FBlueprintAddVariableOptions SetOpt; SetOpt.ContainerType = EBlueprintContainerType::Set;
			UBlueprintToolset::AddVariable(Blueprint, TEXT("MyIntSet"), TEXT("int"), SetOpt);

			FBlueprintAddVariableOptions MapOpt; MapOpt.ContainerType = EBlueprintContainerType::Map;
			UBlueprintToolset::AddVariable(Blueprint, TEXT("MyIntMap"), TEXT("int"), MapOpt);

			UBlueprintToolset::CompileBlueprint(Blueprint, false);
			UClass* GeneratedClass = Blueprint->GeneratedClass;

			TestNotNull(TEXT("MyIntArray is an array property"),
				CastField<FArrayProperty>(GeneratedClass->FindPropertyByName(TEXT("MyIntArray"))));
			TestNotNull(TEXT("MyHitArray (struct) is an array property"),
				CastField<FArrayProperty>(GeneratedClass->FindPropertyByName(TEXT("MyHitArray"))));
			TestNotNull(TEXT("MyActorArray (object) is an array property"),
				CastField<FArrayProperty>(GeneratedClass->FindPropertyByName(TEXT("MyActorArray"))));
			TestNotNull(TEXT("MyIntSet is a set property"),
				CastField<FSetProperty>(GeneratedClass->FindPropertyByName(TEXT("MyIntSet"))));
			TestNotNull(TEXT("MyIntMap is a map property"),
				CastField<FMapProperty>(GeneratedClass->FindPropertyByName(TEXT("MyIntMap"))));
		});

		It(TEXT("event dispatchers are excluded from list_variables, but still collide by name"), [this]()
		{
			UBlueprint* Blueprint = CreateActorBlueprint();
			UBlueprintToolset::AddEventDispatcher(Blueprint, TEXT("OnDamaged"));
			bool bFound = false;
			for (const FBlueprintVariableInfo& V : UBlueprintToolset::ListVariables(Blueprint, {}, nullptr, false)) { bFound |= (V.Name == TEXT("OnDamaged")); }
			TestFalse(TEXT("Not listed"), bFound);
			const FString Error = CaptureError([&]() { UBlueprintToolset::AddVariable(Blueprint, TEXT("OnDamaged"), TEXT("int"), {}); });
			TestTrue(TEXT("Still collides"), Error.Contains(TEXT("already exists as")));
		});
	});

	// -------------------------------------------------------------------------
	// Type wording shared by AddVariable, AddFunctionParam and the DSL
	// -------------------------------------------------------------------------

	Describe(TEXT("TypeWording"), [this]()
	{
		It(TEXT("ClassSoftInterfaceMap"), [this]()
		{
			UBlueprint* Blueprint = CreateActorBlueprint(TEXT("TypeWording"));
			ExpectTerminalType(TEXT("class reference"), AddedVariableType(Blueprint, TEXT("PawnClass"), TEXT("Pawn Class Reference")),
				UEdGraphSchema_K2::PC_Class, APawn::StaticClass());
			ExpectTerminalType(TEXT("soft object reference"), AddedVariableType(Blueprint, TEXT("SoftActor"), TEXT("Actor Soft Object Reference")),
				UEdGraphSchema_K2::PC_SoftObject, AActor::StaticClass());
			ExpectTerminalType(TEXT("soft class reference"), AddedVariableType(Blueprint, TEXT("SoftActorClass"), TEXT("Actor Soft Class Reference")),
				UEdGraphSchema_K2::PC_SoftClass, AActor::StaticClass());

			FEdGraphPinType InterfaceType;
			InterfaceType.PinCategory = UEdGraphSchema_K2::PC_Interface;
			InterfaceType.PinSubCategoryObject = UActorSoundParameterInterface::StaticClass();
			const FString InterfaceText = UE::BlueprintReferences::PinTypeToText(InterfaceType);
			ExpectTerminalType(InterfaceText, AddedVariableType(Blueprint, TEXT("SoundParameters"), InterfaceText),
				UEdGraphSchema_K2::PC_Interface, UActorSoundParameterInterface::StaticClass());

			const UEnum* Enum = StaticEnum<EEndPlayReason::Type>();
			const FString MapText = FString::Printf(TEXT("Map of %s Enum to Float"), *Enum->GetName());
			const TOptional<FEdGraphPinType> MapType = AddedVariableType(Blueprint, TEXT("ReasonWeights"), MapText);
			if (TestTrue(TEXT("map variable exists"), MapType.IsSet()))
			{
				TestEqual(TEXT("map container"), MapType->ContainerType, EPinContainerType::Map);
				TestEqual(TEXT("map key category"), MapType->PinCategory, UEdGraphSchema_K2::PC_Byte);
				TestEqual(TEXT("map key enum"), static_cast<const UObject*>(MapType->PinSubCategoryObject.Get()), static_cast<const UObject*>(Enum));
				TestEqual(TEXT("map value category"), MapType->PinValueType.TerminalCategory, UEdGraphSchema_K2::PC_Real);
				TestEqual(TEXT("map value precision"), MapType->PinValueType.TerminalSubCategory, UEdGraphSchema_K2::PC_Double);
			}

			UEdGraph* FuncGraph = UBlueprintToolset::AddFunctionGraph(Blueprint, TEXT("TakesPawnClass"), {});
			const FString ParamError = CaptureError([FuncGraph]()
			{
				UBlueprintToolset::AddFunctionParam(FuncGraph, TEXT("PawnClass"), TEXT("Pawn Class Reference"), true, {});
			});
			TestEqual(TEXT("param: no error"), ParamError, FString());
			const UEdGraphPin* ParamPin = nullptr;
			for (const UEdGraphNode* Node : FuncGraph->Nodes)
			{
				if (const UK2Node_FunctionEntry* Entry = Cast<UK2Node_FunctionEntry>(Node))
				{
					ParamPin = Entry->FindPin(TEXT("PawnClass"), EGPD_Output);
				}
			}
			if (TestNotNull(TEXT("param added"), ParamPin))
			{
				TestEqual(TEXT("param category"), ParamPin->PinType.PinCategory, UEdGraphSchema_K2::PC_Class);
				TestEqual(TEXT("param class"), static_cast<const UObject*>(ParamPin->PinType.PinSubCategoryObject.Get()), static_cast<const UObject*>(APawn::StaticClass()));
			}
		});

		It(TEXT("NonBlueprintTypeRefused"), [this]()
		{
			UBlueprint* Blueprint = CreateActorBlueprint(TEXT("NonBlueprintType"));
			const FString TextError = CaptureError([Blueprint]()
			{
				UBlueprintToolset::AddVariable(Blueprint, TEXT("ByText"), TEXT("LevelScriptActor Object Reference"), {});
			});
			TestTrue(FString::Printf(TEXT("wording names the class (got: %s)"), *TextError), TextError.Contains(TEXT("LevelScriptActor")));
			TestFalse(TEXT("no variable from wording"), UBlueprintEditorLibrary::GetMemberVariableType(Blueprint, TEXT("ByText")).IsSet());

			const FString ClassError = CaptureError([Blueprint]()
			{
				UBlueprintToolset::AddObjectVariable(Blueprint, TEXT("ByClass"), ALevelScriptActor::StaticClass(), {});
			});
			TestTrue(FString::Printf(TEXT("class argument names the class (got: %s)"), *ClassError), ClassError.Contains(TEXT("LevelScriptActor")));
			TestFalse(TEXT("no Integer variable from the class argument"), UBlueprintEditorLibrary::GetMemberVariableType(Blueprint, TEXT("ByClass")).IsSet());
		});

		It(TEXT("DisplayNameHint"), [this]()
		{
			UBlueprint* Blueprint = CreateActorBlueprint(TEXT("DisplayNameHint"));
			const FString Error = CaptureError([Blueprint]()
			{
				UBlueprintToolset::AddVariable(Blueprint, TEXT("Primitive"), TEXT("Primitive Component Object Reference"), {});
			});
			TestTrue(FString::Printf(TEXT("AddVariable suggests the native spelling (got: %s)"), *Error),
				Error.Contains(TEXT("PrimitiveComponent Object Reference")));

			// The DSL reads :type through PinTypeFromText, so its error carries the same hint.
			FEdGraphPinType Type;
			FString DslError;
			TestFalse(TEXT("the display spelling does not read"),
				UE::BlueprintReferences::PinTypeFromText(TEXT("Array of Primitive Component Object Reference"), Type, DslError));
			TestTrue(FString::Printf(TEXT("PinTypeFromText suggests the native spelling (got: %s)"), *DslError),
				DslError.Contains(TEXT("PrimitiveComponent Object Reference")));
		});

		It(TEXT("ContainerConflictRefused"), [this]()
		{
			UBlueprint* Blueprint = CreateActorBlueprint(TEXT("ContainerConflict"));
			FBlueprintAddVariableOptions ArrayOptions;
			ArrayOptions.ContainerType = EBlueprintContainerType::Array;
			const FString ContainerError = CaptureError([Blueprint, &ArrayOptions]()
			{
				UBlueprintToolset::AddVariable(Blueprint, TEXT("Both"), TEXT("Array of Integer"), ArrayOptions);
			});
			TestTrue(FString::Printf(TEXT("container conflict names ContainerType (got: %s)"), *ContainerError), ContainerError.Contains(TEXT("ContainerType")));
			TestFalse(TEXT("no variable from the conflict"), UBlueprintEditorLibrary::GetMemberVariableType(Blueprint, TEXT("Both")).IsSet());

			const FString ByRefError = CaptureError([Blueprint]()
			{
				UBlueprintToolset::AddVariable(Blueprint, TEXT("ByRef"), TEXT("Integer (by ref)"), {});
			});
			TestTrue(FString::Printf(TEXT("by-ref names the suffix (got: %s)"), *ByRefError), ByRefError.Contains(TEXT("(by ref)")));
			TestNotEqual(TEXT("each refusal has its own message"), ByRefError, ContainerError);
			TestFalse(TEXT("no by-ref variable"), UBlueprintEditorLibrary::GetMemberVariableType(Blueprint, TEXT("ByRef")).IsSet());

			UEdGraph* FuncGraph = UBlueprintToolset::AddFunctionGraph(Blueprint, TEXT("TakesInteger"), {});
			const FString ParamError = CaptureError([FuncGraph]()
			{
				UBlueprintToolset::AddFunctionParam(FuncGraph, TEXT("Value"), TEXT("Integer (by ref)"), true, {});
			});
			TestTrue(FString::Printf(TEXT("param by-ref points at bPassByReference (got: %s)"), *ParamError), ParamError.Contains(TEXT("bPassByReference")));
		});

		It(TEXT("ShorthandByRefRefused"), [this]()
		{
			// Shorthands are read only by the fallback path, so " (by ref)" must be refused before either path reads the type.
			UBlueprint* Blueprint = CreateActorBlueprint(TEXT("ShorthandByRef"));
			const FString VariableError = CaptureError([Blueprint]()
			{
				UBlueprintToolset::AddVariable(Blueprint, TEXT("ByRef"), TEXT("int (by ref)"), {});
			});
			TestTrue(FString::Printf(TEXT("variable by-ref refusal for a shorthand (got: %s)"), *VariableError),
				VariableError.Contains(TEXT("ends in \" (by ref)\", which a variable cannot be")));
			TestFalse(TEXT("no by-ref shorthand variable"), UBlueprintEditorLibrary::GetMemberVariableType(Blueprint, TEXT("ByRef")).IsSet());

			UEdGraph* FuncGraph = UBlueprintToolset::AddFunctionGraph(Blueprint, TEXT("TakesShorthand"), {});
			for (const TCHAR* TypeName : { TEXT("int (by ref)"), TEXT("Vector (by ref)") })
			{
				const FString ParamError = CaptureError([FuncGraph, TypeName]()
				{
					UBlueprintToolset::AddFunctionParam(FuncGraph, TEXT("Value"), TypeName, true, {});
				});
				TestTrue(FString::Printf(TEXT("param by-ref refusal for \"%s\" points at bPassByReference (got: %s)"), TypeName, *ParamError),
					ParamError.Contains(TEXT("ends in \" (by ref)\". Spell the type without it, and set Options.bPassByReference")));
			}
		});

		It(TEXT("UnknownTypeLeadsWithExamples"), [this]()
		{
			UBlueprint* Blueprint = CreateActorBlueprint(TEXT("UnknownType"));
			const FString Error = CaptureError([Blueprint]()
			{
				UBlueprintToolset::AddVariable(Blueprint, TEXT("Mystery"), TEXT("NoSuchTypeAnywhere"), {});
			});
			for (const TCHAR* Example : { TEXT("Integer"), TEXT("Pawn Class Reference"), TEXT("Map of") })
			{
				TestTrue(FString::Printf(TEXT("names %s (got: %s)"), Example, *Error), Error.Contains(Example));
			}
		});

		It(TEXT("BasicFloatIsReal"), [this]()
		{
			for (const TCHAR* Name : { TEXT("float"), TEXT("double") })
			{
				const FEdGraphPinType Type = UBlueprintEditorLibrary::GetBasicTypeByName(Name);
				TestEqual(FString::Printf(TEXT("%s is real"), Name), Type.PinCategory, UEdGraphSchema_K2::PC_Real);
			}
		});
	});

	Describe(TEXT("AddVariable"), [this]()
	{
		It(TEXT("LibraryRefused"), [this]()
		{
			UBlueprint* FunctionLibrary = CreateTypedBlueprint(TEXT("FunctionLibrary"), UBlueprintFunctionLibrary::StaticClass(), BPTYPE_FunctionLibrary);
			UBlueprint* MacroLibrary = CreateTypedBlueprint(TEXT("MacroLibrary"), AActor::StaticClass(), BPTYPE_MacroLibrary);
			UBlueprint* Interface = CreateInterfaceBlueprint(TEXT("LibraryRefused"));
			for (UBlueprint* Blueprint : { FunctionLibrary, MacroLibrary, Interface })
			{
				if (!TestNotNull(TEXT("fixture created"), Blueprint))
				{
					continue;
				}
				const FString Error = CaptureError([Blueprint]() { UBlueprintToolset::AddVariable(Blueprint, TEXT("Count"), TEXT("Integer"), {}); });
				TestTrue(FString::Printf(TEXT("%s refuses (got: %s)"), *Blueprint->GetName(), *Error), Error.Contains(Blueprint->GetName()));
				TestFalse(FString::Printf(TEXT("%s holds no variable"), *Blueprint->GetName()),
					UBlueprintEditorLibrary::GetMemberVariableType(Blueprint, TEXT("Count")).IsSet());
			}
		});
	});

	Describe(TEXT("ChangeVariableType"), [this]()
	{
		It(TEXT("IncludesContainer"), [this]()
		{
			UBlueprint* Blueprint = CreateActorBlueprint(TEXT("ChangeVariableType"));
			ExpectTerminalType(TEXT("added"), AddedVariableType(Blueprint, TEXT("Score"), TEXT("Integer")), UEdGraphSchema_K2::PC_Int, nullptr);
			UEdGraph* Graph = EventGraph(Blueprint);
			UEdGraphNode* Getter = UBlueprintToolset::CreateNodeByPaletteId(Graph, TEXT("Variables|GetScore"), FIntPoint(0, 0));
			UEdGraphNode* Setter = UBlueprintToolset::CreateNodeByPaletteId(Graph, TEXT("Variables|SetScore"), FIntPoint(400, 0));
			if (!TestNotNull(TEXT("getter created"), Getter) || !TestNotNull(TEXT("setter created"), Setter))
			{
				return;
			}
			// The value pin of each node, which carries the variable's type.
			const auto ValuePinType = [](UEdGraphNode* Node, EEdGraphPinDirection Direction)
			{
				const UEdGraphPin* Pin = Node->FindPin(TEXT("Score"), Direction);
				return Pin ? Pin->PinType : FEdGraphPinType();
			};

			const FString ToArrayError = CaptureError([Blueprint]() { UBlueprintToolset::ChangeVariableType(Blueprint, TEXT("Score"), TEXT("Array of Integer")); });
			TestEqual(TEXT("to array: no error"), ToArrayError, FString());
			const TOptional<FEdGraphPinType> ArrayType = UBlueprintEditorLibrary::GetMemberVariableType(Blueprint, TEXT("Score"));
			if (TestTrue(TEXT("still a variable"), ArrayType.IsSet()))
			{
				TestEqual(TEXT("array container"), ArrayType->ContainerType, EPinContainerType::Array);
				TestEqual(TEXT("array element"), ArrayType->PinCategory, UEdGraphSchema_K2::PC_Int);
			}
			TestEqual(TEXT("getter refreshed to array"), ValuePinType(Getter, EGPD_Output).ContainerType, EPinContainerType::Array);
			TestEqual(TEXT("setter refreshed to array"), ValuePinType(Setter, EGPD_Input).ContainerType, EPinContainerType::Array);

			const FString BackError = CaptureError([Blueprint]() { UBlueprintToolset::ChangeVariableType(Blueprint, TEXT("Score"), TEXT("Integer")); });
			TestEqual(TEXT("back: no error"), BackError, FString());
			ExpectTerminalType(TEXT("back"), UBlueprintEditorLibrary::GetMemberVariableType(Blueprint, TEXT("Score")), UEdGraphSchema_K2::PC_Int, nullptr);
			TestEqual(TEXT("getter refreshed back"), ValuePinType(Getter, EGPD_Output).ContainerType, EPinContainerType::None);
			TestEqual(TEXT("getter category back"), ValuePinType(Getter, EGPD_Output).PinCategory, UEdGraphSchema_K2::PC_Int);
			TestEqual(TEXT("setter refreshed back"), ValuePinType(Setter, EGPD_Input).ContainerType, EPinContainerType::None);

			const FString MissingError = CaptureError([Blueprint]() { UBlueprintToolset::ChangeVariableType(Blueprint, TEXT("Scroe"), TEXT("Integer")); });
			TestTrue(FString::Printf(TEXT("unknown variable is named (got: %s)"), *MissingError), MissingError.Contains(TEXT("Scroe")));
			const FString BadTypeError = CaptureError([Blueprint]() { UBlueprintToolset::ChangeVariableType(Blueprint, TEXT("Score"), TEXT("NoSuchTypeAnywhere")); });
			TestTrue(FString::Printf(TEXT("unknown type is named (got: %s)"), *BadTypeError), BadTypeError.Contains(TEXT("NoSuchTypeAnywhere")));
			ExpectTerminalType(TEXT("unchanged after refusals"), UBlueprintEditorLibrary::GetMemberVariableType(Blueprint, TEXT("Score")), UEdGraphSchema_K2::PC_Int, nullptr);
			UBlueprintToolset::CompileBlueprint(Blueprint, false);
			TestEqual(TEXT("compiles after the round trip"), Blueprint->Status, BS_UpToDate);
		});

		It(TEXT("RefusesEventDispatcher"), [this]()
		{
			UBlueprint* Blueprint = CreateActorBlueprint(TEXT("ChangeVariableTypeDispatcher"));
			if (!TestNotNull(TEXT("dispatcher added"), UBlueprintToolset::AddEventDispatcher(Blueprint, TEXT("OnDamaged"))))
			{
				return;
			}
			const FString Error = CaptureError([Blueprint]() { UBlueprintToolset::ChangeVariableType(Blueprint, TEXT("OnDamaged"), TEXT("Integer")); });
			TestTrue(FString::Printf(TEXT("the refusal names the dispatcher (got: %s)"), *Error),
				Error.Contains(TEXT("\"OnDamaged\"")) && Error.Contains(TEXT("event dispatcher")));
			const int32 VarIndex = FBlueprintEditorUtils::FindNewVariableIndex(Blueprint, TEXT("OnDamaged"));
			if (TestNotEqual(TEXT("the dispatcher survives"), VarIndex, static_cast<int32>(INDEX_NONE)))
			{
				TestEqual(TEXT("still a dispatcher"), Blueprint->NewVariables[VarIndex].VarType.PinCategory, UEdGraphSchema_K2::PC_MCDelegate);
			}
		});
	});

	Describe(TEXT("VariableTools"), [this]()
	{
		It(TEXT("ParameterNamesConsistent"), [this]()
		{
			// Every tool that acts on one named variable takes that name as VariableName.
			TArray<FString> Checked;
			for (TFieldIterator<UFunction> FunctionIt(UBlueprintToolset::StaticClass(), EFieldIterationFlags::None); FunctionIt; ++FunctionIt)
			{
				const UFunction* Function = *FunctionIt;
				const FString FunctionName = Function->GetName();
				const bool bIsTool = Function->HasMetaData(TEXT("AICallable")) || Function->HasMetaData(TEXT("PythonCallable"));
				if (!bIsTool || !FunctionName.Contains(TEXT("Variable")) || FunctionName.Contains(TEXT("Variables")))
				{
					continue;
				}
				TArray<FString> ParamNames;
				for (TFieldIterator<FProperty> ParamIt(Function); ParamIt && ParamIt->HasAnyPropertyFlags(CPF_Parm); ++ParamIt)
				{
					if (!ParamIt->HasAnyPropertyFlags(CPF_ReturnParm))
					{
						ParamNames.Add(ParamIt->GetName());
					}
				}
				TestTrue(FString::Printf(TEXT("%s takes VariableName (params: %s)"), *FunctionName, *FString::Join(ParamNames, TEXT(", "))),
					ParamNames.Contains(TEXT("VariableName")));
				TestFalse(FString::Printf(TEXT("%s has no bare Name param"), *FunctionName), ParamNames.Contains(TEXT("Name")));
				Checked.Add(FunctionName);
			}
			for (const TCHAR* Expected : { TEXT("AddVariable"), TEXT("AddStructVariable"), TEXT("AddObjectVariable"), TEXT("RemoveVariable"), TEXT("SetVariableCategory") })
			{
				TestTrue(FString::Printf(TEXT("%s was checked (checked: %s)"), Expected, *FString::Join(Checked, TEXT(", "))), Checked.Contains(Expected));
			}
		});
	});

	// -------------------------------------------------------------------------
	// Variable get/set node creation & resolution
	// -------------------------------------------------------------------------

	Describe(TEXT("CreateNodeByPaletteId: Variables| resolution"), [this]()
	{
		It(TEXT("creates component getter/setter nodes via Variables|Default|"), [this]()
		{
			UBlueprint* Blueprint = CreateActorBlueprint();
			NewObject<UStaticMeshComponent>(Blueprint->GeneratedClass->GetDefaultObject(), TEXT("Turret"));
			// This fixture uses a plain NewObject sibling, not an SCS node, so the
			// subobject-based SCS resolution path isn't exercised here; this checks resolution
			// against a real self-scoped member of the same name instead.
			UBlueprintToolset::AddObjectVariable(Blueprint, TEXT("Turret"), UStaticMeshComponent::StaticClass(), {});
			UEdGraph* Graph = EventGraph(Blueprint);
			UEdGraphNode* Getter = UBlueprintToolset::CreateNodeByPaletteId(Graph, TEXT("Variables|GetTurret"), FIntPoint(0, 0));
			TestTrue(TEXT("Getter created"), Getter->IsA<UK2Node_VariableGet>());
			UEdGraphNode* Setter = UBlueprintToolset::CreateNodeByPaletteId(Graph, TEXT("Variables|SetTurret"), FIntPoint(400, 0));
			TestTrue(TEXT("Setter created"), Setter->IsA<UK2Node_VariableSet>());
		});

		It(TEXT("creates local variable getter/setter nodes, categorized or not"), [this]()
		{
			UBlueprint* Blueprint = CreateActorBlueprint();
			UEdGraph* Graph = UBlueprintToolset::AddFunctionGraph(Blueprint, TEXT("MyFunction"), {});
			FBlueprintAddVariableOptions LocalOpt; LocalOpt.Graph = TObjectPtr<UEdGraph>(Graph);
			UBlueprintToolset::AddVariable(Blueprint, TEXT("MyLocal"), TEXT("int"), LocalOpt);
			UEdGraphNode* Getter = UBlueprintToolset::CreateNodeByPaletteId(Graph, TEXT("Variables|GetMyLocal"), FIntPoint(0, 200));
			TestTrue(TEXT("Getter created"), Getter->IsA<UK2Node_VariableGet>());
			UEdGraphNode* Setter = UBlueprintToolset::CreateNodeByPaletteId(Graph, TEXT("Variables|SetMyLocal"), FIntPoint(400, 200));
			TestTrue(TEXT("Setter created"), Setter->IsA<UK2Node_VariableSet>());

			FBlueprintAddVariableOptions CategorizedOpt; CategorizedOpt.Graph = TObjectPtr<UEdGraph>(Graph); CategorizedOpt.Category = FString(TEXT("Counters"));
			UBlueprintToolset::AddVariable(Blueprint, TEXT("LocalAnnotated"), TEXT("int"), CategorizedOpt);
			UEdGraphNode* CategorizedGetter = UBlueprintToolset::CreateNodeByPaletteId(Graph, TEXT("Variables|GetLocalAnnotated"), FIntPoint(0, 400));
			TestNotNull(TEXT("Resolves via category-less type_id"), CategorizedGetter);
		});

		It(TEXT("the bare self-reference form still creates through the name-based fallback"), [this]()
		{
			UBlueprint* Blueprint = CreateActorBlueprint();
			UEdGraph* Graph = EventGraph(Blueprint);
			UEdGraphNode* Node = UBlueprintToolset::CreateNodeByPaletteId(Graph, TEXT("Variables|Getareferencetoself"), FIntPoint(0, 600));
			TestNotNull(TEXT("Created"), Node);
		});

		It(TEXT("a name that is both local and member is reported ambiguous, not guessed"), [this]()
		{
			UBlueprint* Blueprint = CreateActorBlueprint();
			UEdGraph* Graph = UBlueprintToolset::AddFunctionGraph(Blueprint, TEXT("MyFunction"), {});
			FBlueprintAddVariableOptions LocalOpt; LocalOpt.Graph = TObjectPtr<UEdGraph>(Graph);
			// Add the local first (avoids the engine auto-renaming it to dodge the member).
			UBlueprintToolset::AddVariable(Blueprint, TEXT("Shared"), TEXT("int"), LocalOpt);
			UBlueprintToolset::AddVariable(Blueprint, TEXT("Shared"), TEXT("int"), {});
			const FString Message = CaptureError([&]() { UBlueprintToolset::CreateNodeByPaletteId(Graph, TEXT("Variables|GetShared"), FIntPoint(0, 800)); });
			TestTrue(TEXT("Ambiguous"), Message.Contains(TEXT("ambiguous")));
			TestTrue(TEXT("Names member"), Message.Contains(TEXT("member")));
			TestTrue(TEXT("Names local"), Message.Contains(TEXT("local")));
		});

		It(TEXT("an unresolvable name reports the searched scopes and suggests a close match"), [this]()
		{
			UBlueprint* Blueprint = CreateActorBlueprint();
			UBlueprintToolset::AddVariable(Blueprint, TEXT("Health"), TEXT("int"), {});
			UEdGraph* Graph = EventGraph(Blueprint);
			const FString Message = CaptureError([&]() { UBlueprintToolset::CreateNodeByPaletteId(Graph, TEXT("Variables|GetHelth"), FIntPoint(0, 0)); });
			TestTrue(TEXT("Names typo"), Message.Contains(TEXT("Helth")));
			TestTrue(TEXT("Names scopes searched"), Message.Contains(TEXT("member variable, component, or local variable")));
			TestTrue(TEXT("Suggests Health"), Message.Contains(TEXT("Health")));
		});

		It(TEXT("the unresolved-name message lists only this Blueprint's own names, no inherited ones"), [this]()
		{
			UBlueprint* Blueprint = CreateActorBlueprint();
			UBlueprintToolset::AddVariable(Blueprint, TEXT("Health"), TEXT("float"), {});
			UEdGraph* Graph = EventGraph(Blueprint);
			const FString Message = CaptureError([&]() { UBlueprintToolset::CreateNodeByPaletteId(Graph, TEXT("Variables|GetNotAVariable"), FIntPoint(0, 0)); });
			TestTrue(TEXT("Names own var"), Message.Contains(TEXT("Health")));
			TestFalse(TEXT("No script paths"), Message.Contains(TEXT("/Script/")));
			TestFalse(TEXT("No InitialLifeSpan"), Message.Contains(TEXT("InitialLifeSpan")));
			TestFalse(TEXT("No bNetTemporary"), Message.Contains(TEXT("bNetTemporary")));
		});

		It(TEXT("the setter hint omits read-only variables that the getter hint includes"), [this]()
		{
			UBlueprint* CharacterBp = CreateTestBlueprint(TEXT("CharHint"), ACharacter::StaticClass());
			UBlueprintToolset::AddVariable(CharacterBp, TEXT("Health"), TEXT("float"), {});
			UEdGraph* Graph = EventGraph(CharacterBp);
			const FString GetterMessage = CaptureError([&]() { UBlueprintToolset::CreateNodeByPaletteId(Graph, TEXT("Variables|GetTypo"), FIntPoint(0, 0)); });
			TestTrue(TEXT("Getter hint has Health"), GetterMessage.Contains(TEXT("Health")));
			TestTrue(TEXT("Getter hint has CapsuleComponent"), GetterMessage.Contains(TEXT("CapsuleComponent")));
			const FString SetterMessage = CaptureError([&]() { UBlueprintToolset::CreateNodeByPaletteId(Graph, TEXT("Variables|SetTypo"), FIntPoint(0, 0)); });
			TestTrue(TEXT("Setter hint has Health"), SetterMessage.Contains(TEXT("Health")));
			TestFalse(TEXT("Setter hint omits read-only CapsuleComponent"), SetterMessage.Contains(TEXT("CapsuleComponent")));
		});

		It(TEXT("a Variables| type_id with no Get/Set prefix falls through to the generic message"), [this]()
		{
			UBlueprint* Blueprint = CreateActorBlueprint();
			UEdGraph* Graph = EventGraph(Blueprint);
			const FString Message = CaptureError([&]() { UBlueprintToolset::CreateNodeByPaletteId(Graph, TEXT("Variables|MyFlag"), FIntPoint(0, 0)); });
			TestFalse(TEXT("No fabricated name"), Message.Contains(TEXT("\"lag\"")));
			TestTrue(TEXT("Generic message"), Message.Contains(TEXT("may not be a valid type in this graph")));
		});

		It(TEXT("an inherited but Blueprint-invisible property is refused as inaccessible, not unknown"), [this]()
		{
			UBlueprint* Blueprint = CreateActorBlueprint();
			UEdGraph* Graph = EventGraph(Blueprint);
			const FString Message = CaptureError([&]() { UBlueprintToolset::CreateNodeByPaletteId(Graph, TEXT("Variables|GetbNetTemporary"), FIntPoint(0, 0)); });
			TestTrue(TEXT("Names it"), Message.Contains(TEXT("bNetTemporary")));
			TestTrue(TEXT("Not readable"), Message.Contains(TEXT("is not readable from a Blueprint graph")));
			TestFalse(TEXT("Not called unknown"), Message.Contains(TEXT("is not a member variable")));
		});

		It(TEXT("a BlueprintReadOnly inherited property's getter creates and setter is refused"), [this]()
		{
			UBlueprint* Blueprint = CreateActorBlueprint();
			UEdGraph* Graph = EventGraph(Blueprint);
			UEdGraphNode* Getter = UBlueprintToolset::CreateNodeByPaletteId(Graph, TEXT("Variables|Actor|GetInitialLifeSpan"), FIntPoint(0, 0));
			TestTrue(TEXT("Getter created"), Getter->IsA<UK2Node_VariableGet>());
			const FString Message = CaptureError([&]() { UBlueprintToolset::CreateNodeByPaletteId(Graph, TEXT("Variables|Actor|SetInitialLifeSpan"), FIntPoint(400, 0)); });
			TestTrue(TEXT("Not writable"), Message.Contains(TEXT("is not writable from a Blueprint graph")));
		});

		It(TEXT("qualified (class-path) type_ids name the refused direction too, and generic-unknown for a nonexistent member"), [this]()
		{
			UBlueprint* Blueprint = CreateActorBlueprint();
			UEdGraph* Graph = EventGraph(Blueprint);
			FString Message = CaptureError([&]() { UBlueprintToolset::CreateNodeByPaletteId(Graph, TEXT("Variables|/Script/Engine.Actor|GetbNetTemporary"), FIntPoint(0, 0)); });
			TestTrue(TEXT("Names it"), Message.Contains(TEXT("bNetTemporary")));
			TestTrue(TEXT("Not readable"), Message.Contains(TEXT("is not readable from a Blueprint graph")));
			TestFalse(TEXT("Not generic"), Message.Contains(TEXT("may not be a valid type in this graph")));

			UEdGraphNode* Getter = UBlueprintToolset::CreateNodeByPaletteId(Graph, TEXT("Variables|/Script/Engine.Actor|GetInitialLifeSpan"), FIntPoint(0, 0));
			TestTrue(TEXT("Getter created"), Getter->IsA<UK2Node_VariableGet>());
			Message = CaptureError([&]() { UBlueprintToolset::CreateNodeByPaletteId(Graph, TEXT("Variables|/Script/Engine.Actor|SetInitialLifeSpan"), FIntPoint(400, 0)); });
			TestTrue(TEXT("Names InitialLifeSpan"), Message.Contains(TEXT("InitialLifeSpan")));
			TestTrue(TEXT("Not writable"), Message.Contains(TEXT("is not writable from a Blueprint graph")));
			TestFalse(TEXT("Not generic"), Message.Contains(TEXT("may not be a valid type in this graph")));
		});

		It(TEXT("an inherited getter/setter pair creates via the class-qualified Actor| form"), [this]()
		{
			UBlueprint* Blueprint = CreateActorBlueprint();
			UEdGraph* Graph = EventGraph(Blueprint);
			UEdGraphNode* Getter = UBlueprintToolset::CreateNodeByPaletteId(Graph, TEXT("Variables|Actor|GetCustomTimeDilation"), FIntPoint(0, 1000));
			TestTrue(TEXT("Getter created"), Getter->IsA<UK2Node_VariableGet>());
			UEdGraphNode* Setter = UBlueprintToolset::CreateNodeByPaletteId(Graph, TEXT("Variables|Actor|SetCustomTimeDilation"), FIntPoint(400, 1000));
			TestTrue(TEXT("Setter created"), Setter->IsA<UK2Node_VariableSet>());
		});

		It(TEXT("a name taken verbatim from an include_inherited listing (fully qualified, dotted) still creates"), [this]()
		{
			// list_variables(include_inherited=True) reports inherited members in the fully
			// qualified form "/Script/Engine.Actor.CustomTimeDilation" - a *different* type_id
			// shape than the hand-written "Variables|Actor|GetCustomTimeDilation" above: here the
			// whole qualified name is the self-scoped Decoded segment (no separate class-path
			// middle segment), exercising CreateVariableNode's own owner-path/member-name split
			// rather than the ClassPath-prefixed branch.
			UBlueprint* Blueprint = CreateActorBlueprint();
			TArray<FBlueprintVariableInfo> Inherited = UBlueprintToolset::ListVariables(Blueprint, EBlueprintVariableScope::Member, nullptr, true);
			const FBlueprintVariableInfo* Found = nullptr;
			for (const FBlueprintVariableInfo& V : Inherited)
			{
				if (V.Name.EndsWith(TEXT(".CustomTimeDilation"))) { Found = &V; break; }
			}
			if (!TestNotNull(TEXT("Found qualified name"), Found) || !Found) { return; }
			TestTrue(TEXT("Writable"), Found->bWritable);
			UEdGraph* Graph = EventGraph(Blueprint);
			UEdGraphNode* Getter = UBlueprintToolset::CreateNodeByPaletteId(Graph, TEXT("Variables|Get") + Found->Name, FIntPoint(0, 0));
			TestTrue(TEXT("Getter created"), Getter->IsA<UK2Node_VariableGet>());
			TestEqual(TEXT("Correct title"), Getter->GetNodeTitle(ENodeTitleType::ListView).ToString(), FString(TEXT("Get CustomTimeDilation")));
			UEdGraphNode* Setter = UBlueprintToolset::CreateNodeByPaletteId(Graph, TEXT("Variables|Set") + Found->Name, FIntPoint(400, 0));
			TestTrue(TEXT("Setter created"), Setter->IsA<UK2Node_VariableSet>());
		});

		It(TEXT("a native inherited component resolves via the member API, not the name-based fallback"), [this]()
		{
			// CapsuleComponent on ACharacter is reported class-qualified by ListMemberVariableNames
			// and bare by the subobject gather, so both name sources must resolve to the *same*
			// variable rather than racing as an ambiguity.
			UBlueprint* CharacterBp = CreateTestBlueprint(TEXT("NativeComp"), ACharacter::StaticClass());
			UEdGraph* Graph = EventGraph(CharacterBp);
			UEdGraphNode* Node = UBlueprintToolset::CreateNodeByPaletteId(Graph, TEXT("Variables|GetCapsuleComponent"), FIntPoint(0, 0));
			TestTrue(TEXT("Getter created"), Node->IsA<UK2Node_VariableGet>());
			TestEqual(TEXT("Correct title"), Node->GetNodeTitle(ENodeTitleType::ListView).ToString(), FString(TEXT("Get CapsuleComponent")));
		});

		It(TEXT("a qualified type_id naming a nonexistent member on that class reports the generic message"), [this]()
		{
			// The class-path screen returns unset (not a refusal) for a name the class does not
			// declare at all, so the caller lands on the generic create_node message, not a
			// (wrong) "is not readable" accessibility refusal.
			UBlueprint* Blueprint = CreateActorBlueprint();
			UEdGraph* Graph = EventGraph(Blueprint);
			AddExpectedErrorPlain(TEXT("Failed to find member named NoSuchThing"), EAutomationExpectedErrorFlags::Contains, -1);
			const FString Message = CaptureError([&]() {
				UBlueprintToolset::CreateNodeByPaletteId(Graph, TEXT("Variables|/Script/Engine.Actor|GetNoSuchThing"), FIntPoint(0, 0)); });
			TestTrue(TEXT("Generic message"), Message.Contains(TEXT("may not be a valid type in this graph")));
			TestFalse(TEXT("Not an accessibility refusal"), Message.Contains(TEXT("is not readable from a Blueprint graph")));
		});
	});

	Describe(TEXT("BlueprintEditorLibrary accessibility gates"), [this]()
	{
		It(TEXT("class-scoped accessibility verdicts by direction, unset for an unknown name"), [this]()
		{
			UClass* ActorClass = AActor::StaticClass();
			TOptional<bool> R1 = UBlueprintEditorLibrary::CanUserAccessClassVariable(ActorClass, FName(TEXT("CustomTimeDilation")), true);
			TestTrue(TEXT("Writable"), R1.Get(false));
			TOptional<bool> R2 = UBlueprintEditorLibrary::CanUserAccessClassVariable(ActorClass, FName(TEXT("InitialLifeSpan")), false);
			TestTrue(TEXT("Readable"), R2.Get(false));
			TOptional<bool> R3 = UBlueprintEditorLibrary::CanUserAccessClassVariable(ActorClass, FName(TEXT("InitialLifeSpan")), true);
			TestFalse(TEXT("Not writable"), R3.Get(true));
			TOptional<bool> R4 = UBlueprintEditorLibrary::CanUserAccessClassVariable(ActorClass, FName(TEXT("bNetTemporary")), false);
			TestFalse(TEXT("Not readable"), R4.Get(true));
			TOptional<bool> R5 = UBlueprintEditorLibrary::CanUserAccessClassVariable(ACharacter::StaticClass(), FName(TEXT("InitialLifeSpan")), false);
			TestTrue(TEXT("Inherited chain resolves"), R5.Get(false));
			TOptional<bool> R6 = UBlueprintEditorLibrary::CanUserAccessClassVariable(ActorClass, FName(TEXT("NoSuchThing")), false);
			TestFalse(TEXT("Unset for unknown"), R6.IsSet());
		});

		It(TEXT("member-scoped accessibility verdicts by direction, false for an unknown name"), [this]()
		{
			UBlueprint* Blueprint = CreateActorBlueprint();
			UBlueprintToolset::AddVariable(Blueprint, TEXT("Health"), TEXT("float"), {});
			TestTrue(TEXT("Own readable"), UBlueprintEditorLibrary::CanUserAccessMemberVariable(Blueprint, FName(TEXT("Health")), false));
			TestTrue(TEXT("Own writable"), UBlueprintEditorLibrary::CanUserAccessMemberVariable(Blueprint, FName(TEXT("Health")), true));
			TestTrue(TEXT("Inherited readable"), UBlueprintEditorLibrary::CanUserAccessMemberVariable(Blueprint, FName(TEXT("InitialLifeSpan")), false));
			TestFalse(TEXT("Inherited not writable"), UBlueprintEditorLibrary::CanUserAccessMemberVariable(Blueprint, FName(TEXT("InitialLifeSpan")), true));
			TestFalse(TEXT("Unexposed not readable"), UBlueprintEditorLibrary::CanUserAccessMemberVariable(Blueprint, FName(TEXT("bNetTemporary")), false));
			TestFalse(TEXT("Unknown name false"), UBlueprintEditorLibrary::CanUserAccessMemberVariable(Blueprint, FName(TEXT("NoSuchThing")), false));
		});
	});

	// -------------------------------------------------------------------------
	// Delegates / Create Event nodes
	// -------------------------------------------------------------------------

	Describe(TEXT("Create Event nodes and delegate binding"), [this]()
	{
		It(TEXT("lists compatible functions, binds, and reads back the bound name"), [this]()
		{
			UBlueprint* Blueprint = CreateActorBlueprint();
			UBlueprintToolset::CompileBlueprint(Blueprint, false);
			UEdGraph* Graph = EventGraph(Blueprint);
			UK2Node_CreateDelegate* CreateEventNode = CreateEventBoundToCall(Graph, TEXT("SetTimerbyEvent"), TEXT("Delegate"));
			TArray<FString> Compatible = UBlueprintToolset::ListCompatibleEventFunctions(CreateEventNode);
			TestTrue(TEXT("Includes TearOff"), Compatible.Contains(TEXT("TearOff")));
			TestEqual(TEXT("Unbound initially"), UBlueprintToolset::GetCreateEventFunction(CreateEventNode), FString());
			UBlueprintToolset::SetCreateEventFunction(CreateEventNode, TEXT("TearOff"));
			TestEqual(TEXT("Bound"), UBlueprintToolset::GetCreateEventFunction(CreateEventNode), FString(TEXT("TearOff")));
			UBlueprintToolset::CompileBlueprint(Blueprint, false);
		});

		It(TEXT("listing compatible functions on an unconnected Create Event raises"), [this]()
		{
			UBlueprint* Blueprint = CreateActorBlueprint();
			UBlueprintToolset::CompileBlueprint(Blueprint, false);
			UEdGraph* Graph = EventGraph(Blueprint);
			UEdGraphNode* CreateEventNode = UBlueprintToolset::CreateNode(Graph, TEXT("|CreateDelegate"), FIntPoint::ZeroValue);
			const FString Error = CaptureError([&]() { UBlueprintToolset::ListCompatibleEventFunctions(Cast<UK2Node_CreateDelegate>(CreateEventNode)); });
			TestFalse(TEXT("Raises"), Error.IsEmpty());
		});

		It(TEXT("binding an incompatible function name raises"), [this]()
		{
			UBlueprint* Blueprint = CreateActorBlueprint();
			UBlueprintToolset::CompileBlueprint(Blueprint, false);
			UEdGraph* Graph = EventGraph(Blueprint);
			UK2Node_CreateDelegate* CreateEventNode = CreateEventBoundToCall(Graph, TEXT("SetTimerbyEvent"), TEXT("Delegate"));
			const FString Error = CaptureError([&]() { UBlueprintToolset::SetCreateEventFunction(CreateEventNode, TEXT("NotAFunction")); });
			TestFalse(TEXT("Raises"), Error.IsEmpty());
		});

		It(TEXT("get_delegate_signature reports each param's passing mode in add_function_param's terms"), [this]()
		{
			UBlueprint* Blueprint = CreateActorBlueprint();
			UBlueprintToolset::CompileBlueprint(Blueprint, false);
			UEdGraph* Graph = EventGraph(Blueprint);
			UK2Node_CreateDelegate* CreateEventNode = CreateEventBoundToCall(Graph, TEXT("SwapAudioOutputDevice"), TEXT("OnCompletedDeviceSwap"));
			const FString Signature = UBlueprintToolset::GetDelegateSignature(CreateEventNode);
			TestTrue(TEXT("Names param"), Signature.Contains(TEXT("SwapResult")));
			TestTrue(TEXT("pass_by_reference=True"), Signature.Contains(TEXT("pass_by_reference=True")));
			TestTrue(TEXT("is_const=True"), Signature.Contains(TEXT("is_const=True")));
		});

		It(TEXT("a handler authored with pass_by_reference+is_const matches a 'const T&' delegate param; by-value does not"), [this]()
		{
			UBlueprint* Blueprint = CreateActorBlueprint();
			UBlueprintToolset::CompileBlueprint(Blueprint, false);
			UEdGraph* Graph = EventGraph(Blueprint);
			UK2Node_CreateDelegate* CreateEventNode = CreateEventBoundToCall(Graph, TEXT("SwapAudioOutputDevice"), TEXT("OnCompletedDeviceSwap"));
			UEdGraph* Handler = UBlueprintToolset::AddFunctionGraph(Blueprint, TEXT("HandleDeviceSwap"), {});
			FBlueprintFunctionParamOptions Options;
			Options.bPassByReference = true;
			Options.bIsConst = true;
			UBlueprintToolset::AddStructFunctionParam(Handler, TEXT("SwapResult"), FindObject<UScriptStruct>(nullptr, TEXT("/Script/AudioMixer.SwapAudioOutputResult")), true, Options);
			UBlueprintToolset::CompileBlueprint(Blueprint, false);
			TestTrue(TEXT("Compatible"), UBlueprintToolset::ListCompatibleEventFunctions(CreateEventNode).Contains(TEXT("HandleDeviceSwap")));
			UBlueprintToolset::SetCreateEventFunction(CreateEventNode, TEXT("HandleDeviceSwap"));
			TestEqual(TEXT("Bound"), UBlueprintToolset::GetCreateEventFunction(CreateEventNode), FString(TEXT("HandleDeviceSwap")));
		});

		It(TEXT("a by-value handler cannot match 'const T&', and the error names both signatures"), [this]()
		{
			UBlueprint* Blueprint = CreateActorBlueprint();
			UBlueprintToolset::CompileBlueprint(Blueprint, false);
			UEdGraph* Graph = EventGraph(Blueprint);
			UK2Node_CreateDelegate* CreateEventNode = CreateEventBoundToCall(Graph, TEXT("SwapAudioOutputDevice"), TEXT("OnCompletedDeviceSwap"));
			UEdGraph* Handler = UBlueprintToolset::AddFunctionGraph(Blueprint, TEXT("HandleDeviceSwap"), {});
			UBlueprintToolset::AddStructFunctionParam(
				Handler, TEXT("SwapResult"), FindObject<UScriptStruct>(nullptr, TEXT("/Script/AudioMixer.SwapAudioOutputResult")), true, {});
			UBlueprintToolset::CompileBlueprint(Blueprint, false);
			TestFalse(TEXT("Not compatible"), UBlueprintToolset::ListCompatibleEventFunctions(CreateEventNode).Contains(TEXT("HandleDeviceSwap")));
			const FString Message = CaptureError([&]() { UBlueprintToolset::SetCreateEventFunction(CreateEventNode, TEXT("HandleDeviceSwap")); });
			TestTrue(TEXT("Required signature names pass_by_reference=True"), Message.Contains(TEXT("pass_by_reference=True")));
			TestTrue(TEXT("Recommends AddMatchingDelegateFunction"), Message.Contains(TEXT("AddMatchingDelegateFunction")));
			TestTrue(TEXT("Names the candidate's own signature"), Message.Contains(TEXT("\"HandleDeviceSwap\" has signature:")));
			TestTrue(TEXT("Candidate signature is by-value"), Message.Contains(TEXT("pass_by_reference=False")));
		});

		It(TEXT("a non-const by-reference param is described as an input, not an output"), [this]()
		{
			// Only HasFunctionAnyOutputParameter decides whether a custom event can implement a
			// signature, so a description that called a by-ref-non-const param an output would
			// send the caller to AddMatchingDelegateFunction when the event form would work.
			UBlueprint* Blueprint = CreateActorBlueprint();
			UEdGraph* Handler = UBlueprintToolset::AddFunctionGraph(Blueprint, TEXT("HandleByRef"), {});
			FBlueprintFunctionParamOptions ByRefOnly;
			ByRefOnly.bPassByReference = true;
			UBlueprintToolset::AddFunctionParam(Handler, TEXT("Value"), TEXT("int"), true, ByRefOnly);
			UBlueprintToolset::CompileBlueprint(Blueprint, false);
			UEdGraph* Graph = EventGraph(Blueprint);
			UK2Node_CreateDelegate* CreateEventNode = CreateEventBoundToCall(Graph, TEXT("SwapAudioOutputDevice"), TEXT("OnCompletedDeviceSwap"));
			const FString Described = UBlueprintEditorLibrary::DescribeFunctionInDelegateScope(CreateEventNode, FName(TEXT("HandleByRef")));
			TestTrue(TEXT("Described as input, by reference"), Described.Contains(TEXT("input, pass_by_reference=True, is_const=False")));
			TestFalse(TEXT("Not described as output"), Described.Contains(TEXT("[output]")));
		});

		It(TEXT("AddMatchingDelegateFunction authors a bindable handler and is idempotent"), [this]()
		{
			UBlueprint* Blueprint = CreateActorBlueprint();
			UBlueprintToolset::CompileBlueprint(Blueprint, false);
			UEdGraph* Graph = EventGraph(Blueprint);
			UK2Node_CreateDelegate* CreateEventNode = CreateEventBoundToCall(Graph, TEXT("SwapAudioOutputDevice"), TEXT("OnCompletedDeviceSwap"));
			UEdGraph* HandlerGraph = UBlueprintToolset::AddMatchingDelegateFunction(CreateEventNode, TEXT("HandleDeviceSwap"));
			TestEqual(TEXT("Named"), HandlerGraph->GetName(), FString(TEXT("HandleDeviceSwap")));
			TestEqual(TEXT("Bound"), UBlueprintToolset::GetCreateEventFunction(CreateEventNode), FString(TEXT("HandleDeviceSwap")));
			UBlueprintToolset::CompileBlueprint(Blueprint, false);
			TestEqual(TEXT("Idempotent"), UBlueprintToolset::AddMatchingDelegateFunction(CreateEventNode, FString()), HandlerGraph);
		});

		It(TEXT("AddMatchingDelegateFunction generates a name when none is given"), [this]()
		{
			UBlueprint* Blueprint = CreateActorBlueprint();
			UBlueprintToolset::CompileBlueprint(Blueprint, false);
			UEdGraph* Graph = EventGraph(Blueprint);
			UK2Node_CreateDelegate* CreateEventNode = CreateEventBoundToCall(Graph, TEXT("SwapAudioOutputDevice"), TEXT("OnCompletedDeviceSwap"));
			UEdGraph* HandlerGraph = UBlueprintToolset::AddMatchingDelegateFunction(CreateEventNode, FString());
			TestEqual(TEXT("Named to match binding"), HandlerGraph->GetName(), UBlueprintToolset::GetCreateEventFunction(CreateEventNode));
		});

		It(TEXT("AddMatchingDelegateFunction refuses to overwrite a mismatched existing graph"), [this]()
		{
			UBlueprint* Blueprint = CreateActorBlueprint();
			UBlueprintToolset::CompileBlueprint(Blueprint, false);
			UEdGraph* Graph = EventGraph(Blueprint);
			UK2Node_CreateDelegate* CreateEventNode = CreateEventBoundToCall(Graph, TEXT("SwapAudioOutputDevice"), TEXT("OnCompletedDeviceSwap"));
			UEdGraph* Taken = UBlueprintToolset::AddFunctionGraph(Blueprint, TEXT("Taken"), {});
			UBlueprintToolset::AddFunctionParam(Taken, TEXT("Unrelated"), TEXT("int"), true, {});
			const FString Message = CaptureError([&]() { UBlueprintToolset::AddMatchingDelegateFunction(CreateEventNode, TEXT("Taken")); });
			TestTrue(TEXT("Already exists"), Message.Contains(TEXT("already exists")));
			TestFalse(TEXT("Does not recommend itself"), Message.Contains(TEXT("call AddMatchingDelegateFunction")));
		});

		It(TEXT("AddMatchingDelegateFunction requires OutputDelegate connected"), [this]()
		{
			UBlueprint* Blueprint = CreateActorBlueprint();
			UEdGraph* Graph = EventGraph(Blueprint);
			UEdGraphNode* CreateEventNode = UBlueprintToolset::CreateNode(Graph, TEXT("|CreateDelegate"), FIntPoint::ZeroValue);
			const FString Message = CaptureError([&]() { UBlueprintToolset::AddMatchingDelegateFunction(Cast<UK2Node_CreateDelegate>(CreateEventNode), FString()); });
			TestTrue(TEXT("Mentions OutputDelegate"), Message.Contains(TEXT("OutputDelegate")));
		});

		It(TEXT("AddMatchingDelegateEvent authors a bindable custom event and is idempotent"), [this]()
		{
			UBlueprint* Blueprint = CreateActorBlueprint();
			UBlueprintToolset::CompileBlueprint(Blueprint, false);
			UEdGraph* Graph = EventGraph(Blueprint);
			UK2Node_CreateDelegate* CreateEventNode = CreateEventBoundToCall(Graph, TEXT("SwapAudioOutputDevice"), TEXT("OnCompletedDeviceSwap"));
			UEdGraphNode* EventNode = UBlueprintToolset::AddMatchingDelegateEvent(CreateEventNode, TEXT("HandleDeviceSwapEvt"));
			TestEqual(TEXT("Bound"), UBlueprintToolset::GetCreateEventFunction(CreateEventNode), FString(TEXT("HandleDeviceSwapEvt")));
			UBlueprintToolset::CompileBlueprint(Blueprint, false);
			TestEqual(TEXT("Idempotent"), UBlueprintToolset::AddMatchingDelegateEvent(CreateEventNode, FString()), EventNode);
		});

		It(TEXT("AddMatchingDelegateEvent rejects a signature with output params"), [this]()
		{
			UBlueprint* Blueprint = CreateActorBlueprint();
			UBlueprintToolset::CompileBlueprint(Blueprint, false);
			UEdGraph* Graph = EventGraph(Blueprint);
			UK2Node_CreateDelegate* CreateEventNode = CreateEventBoundToCall(Graph, TEXT("AddDisplayDelegate"), TEXT("Delegate"));
			const FString Signature = UBlueprintToolset::GetDelegateSignature(CreateEventNode);
			TestTrue(TEXT("Has output"), Signature.Contains(TEXT("[output]")));
			const FString Message = CaptureError([&]() { UBlueprintToolset::AddMatchingDelegateEvent(CreateEventNode, FString()); });
			TestTrue(TEXT("Recommends the function form"), Message.Contains(TEXT("AddMatchingDelegateFunction")));
			UBlueprintToolset::AddMatchingDelegateFunction(CreateEventNode, TEXT("HandleDisplay"));
			TestEqual(TEXT("Bound to HandleDisplay"), UBlueprintToolset::GetCreateEventFunction(CreateEventNode), FString(TEXT("HandleDisplay")));
			UBlueprintToolset::CompileBlueprint(Blueprint, false);
			TestTrue(TEXT("Now compatible"), UBlueprintToolset::ListCompatibleEventFunctions(CreateEventNode).Contains(TEXT("HandleDisplay")));
		});

		It(TEXT("AddMatchingDelegateEvent will not rewrite an uncompiled event of the same name"), [this]()
		{
			UBlueprint* Blueprint = CreateActorBlueprint();
			UBlueprintToolset::CompileBlueprint(Blueprint, false);
			UEdGraph* Graph = EventGraph(Blueprint);
			UK2Node_CreateDelegate* CreateEventNode = CreateEventBoundToCall(Graph, TEXT("SwapAudioOutputDevice"), TEXT("OnCompletedDeviceSwap"));
			UEdGraphNode* Existing = UBlueprintToolset::AddEvent(Blueprint, TEXT("Custom|Occupied"), FIntPoint(0, -600));
			const FString Error = CaptureError([&]() { UBlueprintToolset::AddMatchingDelegateEvent(CreateEventNode, TEXT("Occupied")); });
			TestFalse(TEXT("Raises"), Error.IsEmpty());
			TestNull(TEXT("Library refuses too"), UBlueprintEditorLibrary::CreateMatchingEventForDelegate(CreateEventNode, FName(TEXT("Occupied"))));
		});

		It(TEXT("AddMatchingDelegateFunction rejects a node scoped to a foreign class"), [this]()
		{
			UBlueprint* Blueprint = CreateActorBlueprint();
			UBlueprintToolset::CompileBlueprint(Blueprint, false);
			UEdGraph* Graph = EventGraph(Blueprint);
			UK2Node_CreateDelegate* CreateEventNode = CreateEventBoundToCall(Graph, TEXT("SwapAudioOutputDevice"), TEXT("OnCompletedDeviceSwap"));
			UBlueprintToolset::AddObjectVariable(Blueprint, TEXT("OtherActor"), AActor::StaticClass(), {});
			UBlueprintToolset::CompileBlueprint(Blueprint, false);
			UEdGraphNode* Getter = UBlueprintToolset::CreateNode(Graph, TEXT("self.OtherActor"), FIntPoint(-400, 0));
			const FBlueprintPinInfo ActorPin = FindPin(NodeInfo(Getter), TEXT("OtherActor"), false);
			const FBlueprintPinInfo SelfPin = FindPin(NodeInfo(CreateEventNode), TEXT("self"), true);
			UBlueprintToolset::ConnectPins(ActorPin.PinId, SelfPin.PinId);
			const FString Message = CaptureError([&]() { UBlueprintToolset::AddMatchingDelegateFunction(CreateEventNode, TEXT("HandleForeign")); });
			TestTrue(TEXT("Mentions self pin"), Message.Contains(TEXT("self pin")));
		});
	});

	Describe(TEXT("GetNodeTypePinsByPaletteId leaves the Blueprint as it was"), [this]()
	{
		It(TEXT("variable get and set ids on the event graph"), [this]()
		{
			UBlueprint* Blueprint = CreateActorBlueprint();
			UBlueprintToolset::AddVariable(Blueprint, TEXT("Counter"), TEXT("int"), {});
			SettleBlueprint(Blueprint);
			ExpectProbeLeavesNothing(Blueprint, EventGraph(Blueprint), TEXT("Variables|GetCounter"));
			ExpectProbeLeavesNothing(Blueprint, EventGraph(Blueprint), TEXT("Variables|SetCounter"));
		});

		It(TEXT("a make-struct id on a function graph"), [this]()
		{
			UBlueprint* Blueprint = CreateActorBlueprint();
			UEdGraph* Graph = UBlueprintToolset::AddFunctionGraph(Blueprint, TEXT("Probed"), {});
			const TArray<FString> Candidates = UBlueprintToolset::FindNodeTypes(Graph, TEXT("MakeMargin"), {});
			const FString* Found = Candidates.FindByPredicate([](const FString& Id) { return Id.EndsWith(TEXT("|Struct|MakeMargin")); });
			const FString MakeMarginId = Found ? *Found : FString();
			if (!TestFalse(*FString::Printf(TEXT("Found a make-struct id among: %s"), *FString::Join(Candidates, TEXT(", "))), MakeMarginId.IsEmpty()))
			{
				return;
			}
			SettleBlueprint(Blueprint);
			ExpectProbeLeavesNothing(Blueprint, Graph, MakeMarginId);
		});

		It(TEXT("an event id for an event the Blueprint lacks"), [this]()
		{
			UBlueprint* Blueprint = CreateActorBlueprint();
			UEdGraph* Graph = EventGraph(Blueprint);
			for (UEdGraphNode* Node : TArray<UEdGraphNode*>(Graph->Nodes))
			{
				const UK2Node_Event* Ghost = Cast<UK2Node_Event>(Node);
				if (Ghost && Ghost->EventReference.GetMemberName() == TEXT("ReceiveTick"))
				{
					UBlueprintToolset::DeleteNode(Node);
				}
			}
			const bool bHasTick = Graph->Nodes.ContainsByPredicate([](const UEdGraphNode* Node)
			{
				const UK2Node_Event* Event = Cast<UK2Node_Event>(Node);
				return Event && Event->EventReference.GetMemberName() == TEXT("ReceiveTick");
			});
			TestFalse(TEXT("Tick is absent before the probe"), bHasTick);
			SettleBlueprint(Blueprint);
			ExpectProbeLeavesNothing(Blueprint, Graph, TEXT("AddEvent|EventTick"));
		});

		It(TEXT("an event id for an event the Blueprint has keeps that node and its wiring"), [this]()
		{
			UBlueprint* Blueprint = CreateActorBlueprint();
			UEdGraph* Graph = EventGraph(Blueprint);
			UEdGraphNode* EventNode = UBlueprintToolset::CreateNodeByPaletteId(Graph, TEXT("AddEvent|EventBeginPlay"), FIntPoint::ZeroValue);
			TWeakObjectPtr<UEdGraphNode> Event(EventNode);
			UEdGraphNode* Print = UBlueprintToolset::CreateNodeByPaletteId(Graph, TEXT("Development|PrintString"), FIntPoint(400, 0));
			UBlueprintToolset::ConnectPins(FindPin(NodeInfo(EventNode), TEXT("then"), false).PinId, FindPin(NodeInfo(Print), TEXT("execute"), true).PinId);
			SettleBlueprint(Blueprint);
			ExpectProbeLeavesNothing(Blueprint, Graph, TEXT("AddEvent|EventBeginPlay"));
			if (!TestTrue(TEXT("Event node survives"), Event.IsValid() && Graph->Nodes.Contains(Event.Get())))
			{
				return;
			}
			check(Event.IsValid());
			const UEdGraphPin* Then = Event->FindPin(TEXT("then"), EGPD_Output);
			TestTrue(TEXT("Then link intact"), Then != nullptr && Then->LinkedTo.Num() == 1 && Then->LinkedTo[0]->GetOwningNode() == Print);
		});

		It(TEXT("an event id for an event the Blueprint has leaves that node where it is"), [this]()
		{
			UBlueprint* Blueprint = CreateActorBlueprint();
			UEdGraph* Graph = EventGraph(Blueprint);
			UEdGraphNode* EventNode = UBlueprintToolset::CreateNodeByPaletteId(Graph, TEXT("AddEvent|EventBeginPlay"), FIntPoint(640, 320));
			if (!TestNotNull(TEXT("BeginPlay placed"), EventNode))
			{
				return;
			}
			const FGuid Guid = EventNode->NodeGuid;
			SettleBlueprint(Blueprint);
			ExpectProbeLeavesNothing(Blueprint, Graph, TEXT("AddEvent|EventBeginPlay"));
			TestEqual(TEXT("Event keeps its position"), FIntPoint(EventNode->NodePosX, EventNode->NodePosY), FIntPoint(640, 320));
			TestEqual(TEXT("Event keeps its GUID"), EventNode->NodeGuid, Guid);
		});

		It(TEXT("a node id probed on a composite sub-graph"), [this]()
		{
			UBlueprint* Blueprint = CreateActorBlueprint();
			UEdGraph* Graph = EventGraph(Blueprint);
			UK2Node_Composite* Composite = NewObject<UK2Node_Composite>(Graph);
			Graph->AddNode(Composite, false, false);
			Composite->PostPlacedNewNode();
			Composite->AllocateDefaultPins();
			if (!TestNotNull(TEXT("Composite has a bound graph"), Composite->BoundGraph.Get()))
			{
				return;
			}
			SettleBlueprint(Blueprint);
			ExpectProbeLeavesNothing(Blueprint, Composite->BoundGraph, TEXT("Development|PrintString"));
		});

		It(TEXT("a custom event id"), [this]()
		{
			UBlueprint* Blueprint = CreateActorBlueprint();
			SettleBlueprint(Blueprint);
			ExpectProbeLeavesNothing(Blueprint, EventGraph(Blueprint), TEXT("AddEvent|Custom|OnProbed"));
		});
	});
}

#endif // WITH_DEV_AUTOMATION_TESTS
