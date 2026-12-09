// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "PCGCommon.h"
#include "PCGEditor.h"
#include "PCGEditorGraph.h"
#include "PCGEditorScriptingLibrary.h"
#include "PCGEditorSubsystem.h"
#include "PCGEditorUtils.h"
#include "PCGGraph.h"
#include "PCGNode.h"
#include "PCGPin.h"
#include "PCGSettings.h"
#include "Dom/JsonObject.h"
#include "Elements/PCGAttributeNoise.h"
#include "Elements/PCGHiGenGridSize.h"
#include "Elements/PCGUserParameterGet.h"
#include "HAL/PlatformTime.h"
#include "Misc/AutomationTest.h"
#include "Nodes/PCGEditorGraphNodeBase.h"
#include "Schema/PCGEditorGraphSchema.h"
#include "Serialization/JsonReader.h"
#include "Serialization/JsonSerializer.h"
#include "Subsystems/AssetEditorSubsystem.h"
#include "Tests/PCGEditorScriptingTestFixture.h"
#include "UObject/StrongObjectPtr.h"
#include "Elements/Metadata/PCGMetadataBitwiseOpElement.h"
#include "Elements/Metadata/PCGMetadataBooleanOpElement.h"

#if WITH_DEV_AUTOMATION_TESTS

namespace NodesTestHelpers
{
	// Node type used for tests that need a stable AICallable node and pin shape.
	const TCHAR* const TestNodeType = TEXT("Attribute Noise");
}

BEGIN_DEFINE_SPEC(FPCGEditorScriptingNodesSpec, "Plugins.PCG.Editor.Scripting.Nodes", PCGEditorScriptingTest::Flags)
	PCG_TEST_EXCEPTION_HELPERS()

	TStrongObjectPtr<UPCGGraph> Graph;
END_DEFINE_SPEC(FPCGEditorScriptingNodesSpec)

void FPCGEditorScriptingNodesSpec::Define()
{
	BeforeEach([this]()
	{
		ExceptionHandler = MakeUnique<UE::ToolsetRegistry::FToolCallExceptionHandler>();
		Graph.Reset(PCGEditorScriptingTest::MakeTransientGraph());
	});

	AfterEach([this]()
	{
		Graph.Reset();
		if (ExceptionHandler.IsValid())
		{
			ExpectNoException();
		}
	});

	Describe(TEXT("PresetPreview"), [this]()
	{
		It(TEXT("starts each preset from fresh settings"), [this]()
		{
			const auto Attribute = PCGEditorUtils::CreatePresetPreview(UPCGAttributeNoiseSettings::StaticClass(), FPCGPreConfiguredSettingsInfo(0));
			const auto Density = PCGEditorUtils::CreatePresetPreview(UPCGAttributeNoiseSettings::StaticClass(), FPCGPreConfiguredSettingsInfo(1));
			const auto* AttributeSettings = Cast<UPCGAttributeNoiseSettings>(Attribute.Settings);
			const auto* DensitySettings = Cast<UPCGAttributeNoiseSettings>(Density.Settings);
			TestNotNull(TEXT("Attribute settings"), AttributeSettings);
			TestNotNull(TEXT("Density settings"), DensitySettings);
			if (AttributeSettings == nullptr || DensitySettings == nullptr)
			{
				return;
			}

			TestEqual(TEXT("Attribute preset selects last attribute"), AttributeSettings->InputSource.ToString(), FString(TEXT("@Last")));
			TestEqual(TEXT("Density preset retains its own default"), DensitySettings->InputSource.ToString(), FString(TEXT("$Density")));
			TestEqual(TEXT("CDO is unchanged"), GetDefault<UPCGAttributeNoiseSettings>()->InputSource.ToString(), FString(TEXT("$Density")));
		});

		It(TEXT("provides graph-owned parameter names and types without changing the target graph"), [this]()
		{
			const FInstancedPropertyBag OriginalParameters = *Graph->GetUserParametersStruct();
			const int32 OriginalNodeCount = Graph->GetNodes().Num();
			const auto Preview = PCGEditorUtils::CreatePresetPreview(
				UPCGUserParameterGetSettings::StaticClass(), FPCGPreConfiguredSettingsInfo(static_cast<int32>(EPCGMetadataTypes::Float)));
			const auto* Settings = Cast<UPCGUserParameterGetSettings>(Preview.Settings);
			TestNotNull(TEXT("Parameter settings"), Settings);
			if (Settings == nullptr)
			{
				return;
			}

			const FPropertyBagPropertyDesc* Parameter = Preview.Graph->GetUserParametersStruct()->FindPropertyDescByName(Settings->PropertyName);
			TestNotNull(TEXT("Parameter exists in preview graph"), Parameter);
			if (Parameter == nullptr)
			{
				return;
			}

			TestEqual(TEXT("Parameter type"), Parameter->ValueType, EPropertyBagPropertyType::Float);
			const TArray<FPCGPinProperties> Pins = Preview.Settings->OutputPinProperties();
			TestEqual(TEXT("One parameter output"), Pins.Num(), 1);
			if (Pins.Num() != 1)
			{
				return;
			}

			TestEqual(TEXT("Pin uses parameter name"), Pins[0].Label, Settings->PropertyName);
			// PCG's property accessor exposes floating-point properties as Double attributes.
			TestEqual(TEXT("Pin derives type from graph"), Pins[0].AllowedTypes.CustomSubtype, static_cast<int32>(EPCGMetadataTypes::Double));
			TestEqual(TEXT("Target node count unchanged"), Graph->GetNodes().Num(), OriginalNodeCount);
			TestTrue(TEXT("Target parameters unchanged"), Graph->GetUserParametersStruct()->Identical(&OriginalParameters, 0));
		});

		It(TEXT("filters grid presets by their configured input pins in the native menu"), [this]()
		{
			UPCGAttributeNoiseSettings* Settings = nullptr;
			UPCGNode* Node = Graph->AddNodeOfType(Settings);
			TestNotNull(TEXT("Source node"), Node);
			if (Node == nullptr)
			{
				return;
			}

			TStrongObjectPtr<UPCGEditorGraph> EditorGraph(NewObject<UPCGEditorGraph>());
			EditorGraph->Schema = UPCGEditorGraphSchema::StaticClass();
			EditorGraph->InitFromNodeGraph(Graph.Get());
			UAssetEditorSubsystem* AssetEditors = GEditor->GetEditorSubsystem<UAssetEditorSubsystem>();
			TestNotNull(TEXT("Asset editor subsystem"), AssetEditors);
			if (AssetEditors == nullptr)
			{
				return;
			}

			const TSharedRef<FPCGEditor> Editor = MakeShared<FPCGEditor>();
			AssetEditors->NotifyAssetOpened(Graph.Get(), &Editor.Get());
			EditorGraph->SetEditor(Editor);
			UPCGEditorGraphNodeBase* EditorNode = EditorGraph->GetEditorNodeFromPCGNode(Node);
			TestNotNull(TEXT("Source editor node"), EditorNode);
			if (EditorNode == nullptr)
			{
				return;
			}

			UEdGraphPin* FromPin = EditorNode->FindPin(PCGPinConstants::DefaultOutputLabel, EGPD_Output);
			TestNotNull(TEXT("Source output pin"), FromPin);
			if (FromPin == nullptr)
			{
				return;
			}

			const FInstancedPropertyBag OriginalParameters = *Graph->GetUserParametersStruct();
			const int32 OriginalNodeCount = Graph->GetNodes().Num();
			for (int32 Mode = 0; Mode < 3; ++Mode)
			{
				// No pin, pin with filtering enabled, then pin with filtering disabled (no owning editor).
				if (Mode == 2)
				{
					EditorGraph->SetEditor({});
				}

				FGraphContextMenuBuilder Menu(EditorGraph.Get());
				Menu.FromPin = Mode == 0 ? nullptr : FromPin;
				const double StartTime = FPlatformTime::Seconds();
				GetDefault<UPCGEditorGraphSchema>()->GetPaletteActions(Menu, FPCGActionsFilter(EditorGraph.Get(), EPCGElementType::Native, {}));
				AddInfo(FString::Printf(TEXT("Native menu mode %d: %d actions in %.2f ms"), Mode, Menu.GetNumActions(),
					1000.0 * (FPlatformTime::Seconds() - StartTime)));

				TSet<FString> Labels;
				for (int32 Index = 0; Index < Menu.GetNumActions(); ++Index)
				{
					const TSharedPtr<FEdGraphSchemaAction>& Action = Menu.GetSchemaAction(Index);
					TestNotNull(TEXT("Menu action"), Action.Get());
					if (Action == nullptr)
					{
						continue;
					}

					Labels.Add(Action->GetMenuDescription().ToString());
				}

				TestEqual(TEXT("Set Grid Size needs no input and is excluded only during filtering"), Labels.Contains(TEXT("Set Grid Size")), Mode != 1);
				TestTrue(TEXT("Change Grid Size accepts the source data"), Labels.Contains(TEXT("Change Grid Size")));
				TestTrue(TEXT("Existing compatible native entry remains"), Labels.Contains(TEXT("Density Noise")));
			}

			TestEqual(TEXT("Menu inspection adds no nodes"), Graph->GetNodes().Num(), OriginalNodeCount);
			TestTrue(TEXT("Menu inspection adds no graph parameters"), Graph->GetUserParametersStruct()->Identical(&OriginalParameters, 0));
		});
	});

	Describe(TEXT("AddNode"), [this]()
	{
		It(TEXT("rolls back graph parameters when a parameter preset fails JSON validation"), [this]()
		{
			const FInstancedPropertyBag OriginalParameters = *Graph->GetUserParametersStruct();
			const int32 OriginalNodeCount = Graph->GetNodes().Num();
			UPCGNode* Node = nullptr;
			ExceptionHandler->CaptureErrorsIn([this, &Node]()
			{
				Node = PCGEditorScriptingTest::GetSubsystem().AddNode(Graph.Get(), TEXT("New Float Parameter"), TEXT("Parameter"), TEXT("{invalid"));
			});
			TestNull(TEXT("Invalid JSON rejects node"), Node);
			TestEqual(TEXT("No node left behind"), Graph->GetNodes().Num(), OriginalNodeCount);
			TestTrue(TEXT("No parameter left behind"), Graph->GetUserParametersStruct()->Identical(&OriginalParameters, 0));
			ExpectExceptionContains(TEXT("Failed to set graph params"));
		});

		It(TEXT("creates distinct operations with the same preset label"), [this]()
		{
			UPCGNode* BooleanNode = nullptr;
			UPCGNode* BitwiseNode = nullptr;
			ExceptionHandler->CaptureErrorsIn([this, &BooleanNode, &BitwiseNode]()
			{
				BooleanNode = PCGEditorScriptingTest::GetSubsystem().AddNode(Graph.Get(), TEXT("And (Attribute Boolean Op)"), TEXT("Boolean"));
				BitwiseNode = PCGEditorScriptingTest::GetSubsystem().AddNode(Graph.Get(), TEXT("And (Attribute Bitwise Op)"), TEXT("Bitwise"));
			});
			TestNotNull(TEXT("Boolean And created"), BooleanNode);
			if (BooleanNode == nullptr)
			{
				return;
			}

			TestNotNull(TEXT("Bitwise And created"), BitwiseNode);
			if (BitwiseNode == nullptr)
			{
				return;
			}

			TestTrue(TEXT("Boolean And uses Boolean settings"), BooleanNode->GetSettings()->IsA<UPCGMetadataBooleanSettings>());
			TestTrue(TEXT("Bitwise And uses Bitwise settings"), BitwiseNode->GetSettings()->IsA<UPCGMetadataBitwiseSettings>());
		});

		It(TEXT("creates independent grid size presets with their configured pins and JSON parameters"), [this]()
		{
			UPCGNode* SetNode = nullptr;
			UPCGNode* ChangeNode = nullptr;
			ExceptionHandler->CaptureErrorsIn([this, &SetNode, &ChangeNode]()
			{
				SetNode = PCGEditorScriptingTest::GetSubsystem().AddNode(Graph.Get(), TEXT("Set Grid Size"), TEXT("SetGrid"),
					TEXT("{\"HiGenGridSize\": \"Grid128\"}"));
				ChangeNode = PCGEditorScriptingTest::GetSubsystem().AddNode(Graph.Get(), TEXT("Change Grid Size"), TEXT("ChangeGrid"));
			});
			TestNotNull(TEXT("Set Grid Size created"), SetNode);
			if (SetNode == nullptr)
			{
				return;
			}

			TestNotNull(TEXT("Change Grid Size created"), ChangeNode);
			if (ChangeNode == nullptr)
			{
				return;
			}

			TestTrue(TEXT("Graph contains Set node"), Graph->GetNodes().Contains(SetNode));
			TestTrue(TEXT("Graph contains Change node"), Graph->GetNodes().Contains(ChangeNode));
			TestEqual(TEXT("Set has no input pins"), SetNode->GetInputPins().Num(), 0);
			TestNull(TEXT("Set has no data output"), SetNode->GetOutputPin(PCGPinConstants::DefaultOutputLabel));
			TestNotNull(TEXT("Set has dependency output"), SetNode->GetOutputPin(PCGPinConstants::DefaultExecutionDependencyLabel));
			TestNotNull(TEXT("Change has data input"), ChangeNode->GetInputPin(PCGPinConstants::DefaultInputLabel));
			TestNotNull(TEXT("Change has data output"), ChangeNode->GetOutputPin(PCGPinConstants::DefaultOutputLabel));
			TestNotNull(TEXT("Set has cell volume output"), SetNode->GetOutputPin(FName("Grid Cell Volume")));
			TestNotNull(TEXT("Change has cell volume output"), ChangeNode->GetOutputPin(FName("Grid Cell Volume")));

			const UPCGHiGenGridSizeSettings* SetSettings = Cast<UPCGHiGenGridSizeSettings>(SetNode->GetSettings());
			TestNotNull(TEXT("Set uses grid size settings"), SetSettings);
			if (SetSettings == nullptr)
			{
				return;
			}

			const UPCGHiGenGridSizeSettings* ChangeSettings = Cast<UPCGHiGenGridSizeSettings>(ChangeNode->GetSettings());
			TestNotNull(TEXT("Change uses grid size settings"), ChangeSettings);
			if (ChangeSettings == nullptr)
			{
				return;
			}

			TestEqual(TEXT("Set preset title"), SetSettings->GetDefaultNodeTitle().ToString(), FString(TEXT("Set Grid Size")));
			TestEqual(TEXT("Change preset title"), ChangeSettings->GetDefaultNodeTitle().ToString(), FString(TEXT("Change Grid Size")));
			TestEqual(TEXT("JSON overrides Set grid size"), SetSettings->GetGrid(), EPCGHiGenGrid::Grid128);
			TestEqual(TEXT("Change retains default grid size"), ChangeSettings->GetGrid(), EPCGHiGenGrid::Grid256);
		});

		It(TEXT("adds a node of the requested native type and applies JsonParams"), [this]()
		{
			UPCGNode* Node = nullptr;
			ExceptionHandler->CaptureErrorsIn([&]()
			{
				Node = PCGEditorScriptingTest::GetSubsystem().AddNode(Graph.Get(), NodesTestHelpers::TestNodeType, TEXT("N1"),
					TEXT("{\"NoiseMin\": 0.25, \"NoiseMax\": 0.75}"));
			});
			TestNotNull(TEXT("Node added"), Node);
			if (Node == nullptr)
			{
				return;
			}
			TestTrue(TEXT("Graph contains node"), Graph->GetNodes().Contains(Node));

			const UPCGAttributeNoiseSettings* Settings =
				Cast<UPCGAttributeNoiseSettings>(Node->GetSettings());
			TestNotNull(TEXT("Attribute Noise settings"), Settings);
			if (Settings == nullptr)
			{
				return;
			}

			{
				TestEqual(TEXT("NoiseMin applied"), Settings->NoiseMin, 0.25f);
				TestEqual(TEXT("NoiseMax applied"), Settings->NoiseMax, 0.75f);
			}
		});

		It(TEXT("rejects an unknown native type"), [this]()
		{
			UPCGNode* Node = nullptr;
			ExceptionHandler->CaptureErrorsIn([&]()
			{
				Node = PCGEditorScriptingTest::GetSubsystem().AddNode(Graph.Get(), TEXT("NotARealNode"), TEXT("N1"));
			});
			TestNull(TEXT("Unknown type yields no node"), Node);
			ExpectExceptionContains(TEXT("does not exist"));
		});
	});

	Describe(TEXT("AddSubgraphNode"), [this]()
	{
		It(TEXT("wraps another UPCGGraph as a subgraph node"), [this]()
		{
			UPCGGraph* Sub = PCGEditorScriptingTest::MakeTransientGraph(TEXT("SubGraph"));
			UPCGNode* Node = nullptr;
			ExceptionHandler->CaptureErrorsIn([&]()
			{
				Node = PCGEditorScriptingTest::GetSubsystem().AddSubgraphNode(Graph.Get(), Sub, TEXT("S1"));
			});
			TestNotNull(TEXT("Subgraph node added"), Node);
			if (Node == nullptr)
			{
				return;
			}

			{
				TestTrue(TEXT("Graph contains subgraph node"), Graph->GetNodes().Contains(Node));
			}
		});
	});

	Describe(TEXT("UpdateNode"), [this]()
	{
		It(TEXT("updates the node title and applies JsonParams"), [this]()
		{
			UPCGSettings* IgnoredDefaults = nullptr;
			UPCGNode* Node = Graph->AddNodeOfType(UPCGAttributeNoiseSettings::StaticClass(), IgnoredDefaults);
			TestNotNull(TEXT("Seed node"), Node);
			if (Node == nullptr)
			{
				return;
			}

			ExceptionHandler->CaptureErrorsIn([&]()
			{
				PCGEditorScriptingTest::GetSubsystem().UpdateNode(Node,
					TEXT("{\"NoiseMin\": 0.1, \"bClampResult\": true}"), TEXT("New Title"));
			});

			TestEqual(TEXT("Title applied"), Node->NodeTitle, FName(TEXT("New Title")));

			const UPCGAttributeNoiseSettings* Settings =
				Cast<UPCGAttributeNoiseSettings>(Node->GetSettings());
			TestNotNull(TEXT("Attribute Noise settings"), Settings);
			if (Settings == nullptr)
			{
				return;
			}

			{
				TestEqual(TEXT("NoiseMin applied"), Settings->NoiseMin, 0.1f);
				TestTrue(TEXT("bClampResult applied"), Settings->bClampResult);
			}
		});

		It(TEXT("rejects malformed JsonParams"), [this]()
		{
			UPCGSettings* IgnoredDefaults = nullptr;
			UPCGNode* Node = Graph->AddNodeOfType(UPCGAttributeNoiseSettings::StaticClass(), IgnoredDefaults);
			TestNotNull(TEXT("Seed node"), Node);
			if (Node == nullptr)
			{
				return;
			}

			ExceptionHandler->CaptureErrorsIn([&]()
			{
				PCGEditorScriptingTest::GetSubsystem().UpdateNode(Node, TEXT("{not json"), TEXT(""));
			});

			TestTrue(TEXT("Reports the parse failure"), ExceptionHandler->GetException().Contains(TEXT("is not a JSON object")));
			ExpectExceptionContains(TEXT("Could not set params on node"));
		});

		It(TEXT("rejects valid JSON that names a non-existent setting"), [this]()
		{
			/* Two errors fire: SetObjectProperties raises naming the unknown key, then
			 * UpdateNode wraps with its own "Could not set params on node" message.
			 */
			UPCGSettings* IgnoredDefaults = nullptr;
			UPCGNode* Node = Graph->AddNodeOfType(UPCGAttributeNoiseSettings::StaticClass(), IgnoredDefaults);
			TestNotNull(TEXT("Seed node"), Node);
			if (Node == nullptr)
			{
				return;
			}

			ExceptionHandler->CaptureErrorsIn([&]()
			{
				PCGEditorScriptingTest::GetSubsystem().UpdateNode(Node,
					TEXT("{\"NotARealSetting\": 42}"), TEXT(""));
			});

			const FString Exception = ExceptionHandler->GetException();
			TestTrue(TEXT("Reports the rejected setting"), Exception.Contains(TEXT("could not be set")));
			TestTrue(TEXT("Reports the node update failure"), Exception.Contains(TEXT("Could not set params on node")));
			ExpectExceptionContains(TEXT("NotARealSetting"));
		});
	});

	Describe(TEXT("SetNodeComment"), [this]()
	{
		It(TEXT("sets the comment text on the node"), [this]()
		{
			UPCGSettings* IgnoredDefaults = nullptr;
			UPCGNode* Node = Graph->AddNodeOfType(UPCGAttributeNoiseSettings::StaticClass(), IgnoredDefaults);
			TestNotNull(TEXT("Seed node"), Node);
			if (Node == nullptr)
			{
				return;
			}

			ExceptionHandler->CaptureErrorsIn([&]()
			{
				PCGEditorScriptingTest::GetSubsystem().SetNodeComment(Node, TEXT("hi"));
			});

			TestEqual(TEXT("Comment applied"), Node->NodeComment, TEXT("hi"));
		});
	});

	Describe(TEXT("GetNodeInfo"), [this]()
	{
		It(TEXT("returns the node's name"), [this]()
		{
			UPCGSettings* IgnoredDefaults = nullptr;
			UPCGNode* Node = Graph->AddNodeOfType(UPCGAttributeNoiseSettings::StaticClass(), IgnoredDefaults);
			TestNotNull(TEXT("Seed node"), Node);
			if (Node == nullptr)
			{
				return;
			}
			Node->Rename(TEXT("N1"));

			FPCGNodeInfo Info;
			ExceptionHandler->CaptureErrorsIn([&]()
			{
				Info = PCGEditorScriptingTest::GetSubsystem().GetNodeInfo(Node);
			});
			TestEqual(TEXT("Node name"), Info.Name, TEXT("N1"));
		});
	});

	Describe(TEXT("RepositionNode"), [this]()
	{
		It(TEXT("updates the node position"), [this]()
		{
			UPCGSettings* IgnoredDefaults = nullptr;
			UPCGNode* Node = Graph->AddNodeOfType(UPCGAttributeNoiseSettings::StaticClass(), IgnoredDefaults);
			TestNotNull(TEXT("Seed node"), Node);
			if (Node == nullptr)
			{
				return;
			}

			ExceptionHandler->CaptureErrorsIn([&]()
			{
				PCGEditorScriptingTest::GetSubsystem().RepositionNode(Node, 7, 11);
			});

			int32 X = 0, Y = 0;
			Node->GetNodePosition(X, Y);
			TestEqual(TEXT("Position X"), X, 7);
			TestEqual(TEXT("Position Y"), Y, 11);
		});
	});

	Describe(TEXT("RemoveNode"), [this]()
	{
		It(TEXT("removes the node from the graph"), [this]()
		{
			UPCGSettings* IgnoredDefaults = nullptr;
			UPCGNode* Node = Graph->AddNodeOfType(UPCGAttributeNoiseSettings::StaticClass(), IgnoredDefaults);
			TestNotNull(TEXT("Seed node"), Node);
			if (Node == nullptr)
			{
				return;
			}

			ExceptionHandler->CaptureErrorsIn([&]()
			{
				PCGEditorScriptingTest::GetSubsystem().RemoveNode(Graph.Get(), Node);
			});

			TestFalse(TEXT("Graph no longer contains the node"), Graph->GetNodes().Contains(Node));
		});

		It(TEXT("rejects a node from a different graph"), [this]()
		{
			UPCGGraph* OtherGraph = PCGEditorScriptingTest::MakeTransientGraph();
			UPCGSettings* IgnoredDefaults = nullptr;
			UPCGNode* Foreign = OtherGraph->AddNodeOfType(UPCGAttributeNoiseSettings::StaticClass(), IgnoredDefaults);
			TestNotNull(TEXT("Foreign node added"), Foreign);
			if (Foreign == nullptr)
			{
				return;
			}

			ExceptionHandler->CaptureErrorsIn([&]()
			{
				PCGEditorScriptingTest::GetSubsystem().RemoveNode(Graph.Get(), Foreign);
			});

			ExpectExceptionContains(TEXT("should belong to the Graph"));
			TestTrue(TEXT("Foreign node still on its own graph"),
				OtherGraph->GetNodes().Contains(Foreign));
		});
	});

	Describe(TEXT("ConnectNodePins / DisconnectNodePins"), [this]()
	{
		It(TEXT("connects then disconnects a self-compatible node pair"), [this]()
		{
			UPCGSettings* IgnoredA = nullptr;
			UPCGSettings* IgnoredB = nullptr;
			UPCGNode* From = Graph->AddNodeOfType(UPCGAttributeNoiseSettings::StaticClass(), IgnoredA);
			UPCGNode* To = Graph->AddNodeOfType(UPCGAttributeNoiseSettings::StaticClass(), IgnoredB);
			TestNotNull(TEXT("From added"), From);
			if (From == nullptr)
			{
				return;
			}

			TestNotNull(TEXT("To added"), To);
			if (From == nullptr || To == nullptr)
			{
				return;
			}

			TArray<FPCGPinProperties> Outputs = From->OutputPinProperties();
			TArray<FPCGPinProperties> Inputs = To->InputPinProperties();
			if (!TestTrue(TEXT("From has output pins"), Outputs.Num() > 0) ||
				!TestTrue(TEXT("To has input pins"), Inputs.Num() > 0))
			{
				return;
			}
			const FString OutLabel = Outputs[0].Label.ToString();
			const FString InLabel = Inputs[0].Label.ToString();

			ExceptionHandler->CaptureErrorsIn([&]()
			{
				PCGEditorScriptingTest::GetSubsystem().ConnectNodePins(From, OutLabel, To, InLabel);
			});

			const UPCGPin* DestPin = To->GetInputPin(Inputs[0].Label);
			TestTrue(TEXT("Destination pin reports connected after Connect"),
				DestPin && DestPin->IsConnected());

			ExceptionHandler->CaptureErrorsIn([&]()
			{
				PCGEditorScriptingTest::GetSubsystem().DisconnectNodePins(From, OutLabel, To, InLabel);
			});

			TestFalse(TEXT("Destination pin no longer connected after Disconnect"),
				DestPin && DestPin->IsConnected());
		});

		It(TEXT("rejects connecting nodes that live on different graphs"), [this]()
		{
			UPCGGraph* OtherGraph = PCGEditorScriptingTest::MakeTransientGraph();
			UPCGSettings* IgnoredA = nullptr;
			UPCGSettings* IgnoredB = nullptr;
			UPCGNode* From = Graph->AddNodeOfType(UPCGAttributeNoiseSettings::StaticClass(), IgnoredA);
			UPCGNode* To = OtherGraph->AddNodeOfType(UPCGAttributeNoiseSettings::StaticClass(), IgnoredB);
			TestNotNull(TEXT("From added"), From);
			if (From == nullptr)
			{
				return;
			}

			TestNotNull(TEXT("To added"), To);
			if (From == nullptr || To == nullptr)
			{
				return;
			}

			TArray<UPCGNode*> Added;
			ExceptionHandler->CaptureErrorsIn([&]()
			{
				Added = PCGEditorScriptingTest::GetSubsystem().ConnectNodePins(From,
					From->OutputPinProperties()[0].Label.ToString(), To,
					To->InputPinProperties()[0].Label.ToString());
			});
			TestEqual(TEXT("ConnectNodePins returns no nodes"), Added.Num(), 0);
			ExpectExceptionContains(TEXT("should belong to the same graph"));
		});
	});

	Describe(TEXT("ListNativeNodes"), [this]()
	{
		It(TEXT("preserves native class titles and disambiguates preset names"), [this]()
		{
			const TArray<FString> Nodes = PCGEditorScriptingTest::GetSubsystem().ListNativeNodes();
			TestTrue(TEXT("Native maths title remains available"), Nodes.Contains(TEXT("Attribute Maths Op")));
			TestTrue(TEXT("Boolean And is discoverable"), Nodes.Contains(TEXT("And (Attribute Boolean Op)")));
			TestTrue(TEXT("Bitwise And is discoverable"), Nodes.Contains(TEXT("And (Attribute Bitwise Op)")));
		});

		It(TEXT("includes both grid size presets"), [this]()
		{
			const TArray<FString> Nodes = PCGEditorScriptingTest::GetSubsystem().ListNativeNodes();
			TestTrue(TEXT("Set Grid Size is discoverable"), Nodes.Contains(TEXT("Set Grid Size")));
			TestTrue(TEXT("Change Grid Size is discoverable"), Nodes.Contains(TEXT("Change Grid Size")));
		});

		It(TEXT("returns names that resolve to non-null PCG settings classes"), [this]()
		{
			TArray<FString> Nodes;
			ExceptionHandler->CaptureErrorsIn([&]()
			{
				Nodes = PCGEditorScriptingTest::GetSubsystem().ListNativeNodes();
			});

			const TMap<FName, PCGEditorScripting::Graph::FNativeNodeSettings> Map =
				PCGEditorScripting::Graph::GetNodeNameToSettingsMap();
			TestEqual(TEXT("All-list size matches registry size"), Nodes.Num(), Map.Num());
			for (const FString& Name : Nodes)
			{
				const PCGEditorScripting::Graph::FNativeNodeSettings* Found = Map.Find(FName(*Name));
				TestNotNull(*FString::Printf(TEXT("'%s' present in node map"), *Name), Found);
				if (Found == nullptr)
				{
					return;
				}

				{
					TestNotNull(*FString::Printf(TEXT("'%s' settings non-null"), *Name), Found->DefaultSettings);
				}
			}
		});
	});

	Describe(TEXT("GetNativeNodeSchema"), [this]()
	{
		It(TEXT("reports configured property defaults for presets and custom converters"), [this]()
		{
			struct FSchemaDefaultCase
			{
				const TCHAR* NodeType;
				const TCHAR* PropertyName;
				const TCHAR* ExpectedDefault;
			};

			for (const FSchemaDefaultCase& Case : {
				FSchemaDefaultCase{TEXT("Not (Attribute Boolean Op)"), TEXT("operation"), TEXT("Not")},
				FSchemaDefaultCase{TEXT("And (Attribute Boolean Op)"), TEXT("operation"), TEXT("And")},
				FSchemaDefaultCase{TEXT("Not (Attribute Boolean Op)"), TEXT("operation"), TEXT("Not")},
				FSchemaDefaultCase{TEXT("Density Noise"), TEXT("inputSource"), TEXT("$Density")}})
			{
				FPCGNativeNodeSchema Schema;
				ExceptionHandler->CaptureErrorsIn([&Schema, &Case]()
				{
					Schema = PCGEditorScriptingTest::GetSubsystem().GetNativeNodeSchema(Case.NodeType);
				});

				TSharedPtr<FJsonObject> Properties;
				const bool bParsed = FJsonSerializer::Deserialize(TJsonReaderFactory<>::Create(Schema.PropertiesSchema), Properties);
				TestTrue(TEXT("Property schema parses"), bParsed);
				if (Properties == nullptr)
				{
					return;
				}

				const TSharedPtr<FJsonObject>* PropertySchema = nullptr;
				TestTrue(TEXT("Property is in schema"), Properties->TryGetObjectField(Case.PropertyName, PropertySchema));
				if (PropertySchema == nullptr || *PropertySchema == nullptr)
				{
					return;
				}

				FString DefaultValue;
				TestTrue(TEXT("Property has a string default"), (*PropertySchema)->TryGetStringField(TEXT("default"), DefaultValue));
				TestEqual(Case.NodeType, DefaultValue, FString(Case.ExpectedDefault));
			}
		});

		It(TEXT("inspects graph parameter presets in a temporary graph"), [this]()
		{
			FPCGNativeNodeSchema Schema;
			ExceptionHandler->CaptureErrorsIn([&Schema]()
			{
				Schema = PCGEditorScriptingTest::GetSubsystem().GetNativeNodeSchema(TEXT("New Float Parameter"));
			});
			TestTrue(TEXT("Schema contains the generated parameter pin"), Schema.OutputPins.ContainsByPredicate([](const FPCGPinInfo& Pin)
			{
				return Pin.Name == TEXT("NewProperty");
			}));
		});

		It(TEXT("reports preset pins without changing defaults or subsequent schema queries"), [this]()
		{
			UPCGSettings* Defaults = PCGEditorScripting::Graph::GetRealDefaultObject(UPCGHiGenGridSizeSettings::StaticClass());
			TestNotNull(TEXT("Grid size defaults exist"), Defaults);
			if (Defaults == nullptr)
			{
				return;
			}

			const FString DefaultTitle = Defaults->GetDefaultNodeTitle().ToString();
			for (const FString& NodeType : {FString(TEXT("Set Grid Size")), FString(TEXT("Change Grid Size")), FString(TEXT("Set Grid Size"))})
			{
				FPCGNativeNodeSchema Schema;
				UPCGNode* Node = nullptr;
				ExceptionHandler->CaptureErrorsIn([this, &NodeType, &Schema, &Node]()
				{
					Schema = PCGEditorScriptingTest::GetSubsystem().GetNativeNodeSchema(NodeType);
					Node = PCGEditorScriptingTest::GetSubsystem().AddNode(Graph.Get(), NodeType, FString());
				});
				TestNotNull(TEXT("Preset node created"), Node);
				if (Node == nullptr)
				{
					return;
				}

				TestEqual(TEXT("Schema preserves preset name"), Schema.Name, NodeType);
				TestEqual(TEXT("Schema exposes the preset's data inputs"), Schema.InputPins.Num(), NodeType == TEXT("Set Grid Size") ? 0 : 1);
				TestEqual(TEXT("Schema output count matches preset"), Schema.OutputPins.Num(), Node->OutputPinProperties().Num());
				for (const FPCGPinInfo& Pin : Schema.InputPins)
				{
					TestNotNull(TEXT("Schema input exists on node"), Node->GetInputPin(FName(Pin.Name)));
				}

				for (const FPCGPinInfo& Pin : Schema.OutputPins)
				{
					TestNotNull(TEXT("Schema output exists on node"), Node->GetOutputPin(FName(Pin.Name)));
				}

				TestEqual(TEXT("Cached defaults retain their title"), Defaults->GetDefaultNodeTitle().ToString(), DefaultTitle);
			}
		});

		It(TEXT("returns the requested node's name"), [this]()
		{
			FPCGNativeNodeSchema Schema;
			ExceptionHandler->CaptureErrorsIn([&]()
			{
				Schema = PCGEditorScriptingTest::GetSubsystem().GetNativeNodeSchema(NodesTestHelpers::TestNodeType);
			});
			TestEqual(TEXT("Schema name"), Schema.Name, FString(NodesTestHelpers::TestNodeType));
		});

		It(TEXT("rejects an unknown node type"), [this]()
		{
			FPCGNativeNodeSchema Schema;
			ExceptionHandler->CaptureErrorsIn([&]()
			{
				Schema = PCGEditorScriptingTest::GetSubsystem().GetNativeNodeSchema(TEXT("NotARealNode"));
			});
			TestEqual(TEXT("Unknown name yields empty schema"), Schema.Name, FString());
			ExpectExceptionContains(TEXT("not in available nodes"));
		});
	});
}

#endif  // WITH_DEV_AUTOMATION_TESTS
