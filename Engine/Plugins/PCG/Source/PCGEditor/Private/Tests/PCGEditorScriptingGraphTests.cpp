// Copyright Epic Games, Inc. All Rights Reserved.

#include "EdGraphSchema_K2.h"
#include "PCGEditorSubsystem.h"
#include "PCGGraph.h"
#include "PCGNode.h"
#include "PCGPin.h"
#include "PCGSettings.h"
#include "AssetRegistry/AssetRegistryModule.h"
#include "AssetRegistry/IAssetRegistry.h"
#include "Dom/JsonObject.h"
#include "Dom/JsonValue.h"
#include "Elements/PCGAttributeNoise.h"
#include "Metadata/PCGMetadataCommon.h"
#include "Misc/AutomationTest.h"
#include "Modules/ModuleManager.h"
#include "Serialization/JsonReader.h"
#include "Serialization/JsonSerializer.h"
#include "Serialization/ObjectReader.h"
#include "Serialization/ObjectWriter.h"
#include "StructUtils/PropertyBag.h"
#include "Tests/PCGEditorScriptingTestFixture.h"
#include "ToolsetRegistry/ToolsetRegistry.h"
#include "UObject/SoftObjectPath.h"
#include "UObject/TextProperty.h"
#include "UObject/UnrealType.h"
#include "ToolsetRegistry/Tests/TestAssetSandbox.h"

#if WITH_DEV_AUTOMATION_TESTS

BEGIN_DEFINE_SPEC(FPCGEditorScriptingGraphSpec, "Plugins.PCG.Editor.Scripting.Graph", PCGEditorScriptingTest::Flags)
	PCG_TEST_EXCEPTION_HELPERS()
END_DEFINE_SPEC(FPCGEditorScriptingGraphSpec)

void FPCGEditorScriptingGraphSpec::Define()
{
	BeforeEach([this]()
	{
		ExceptionHandler = MakeUnique<UE::ToolsetRegistry::FToolCallExceptionHandler>();
	});

	AfterEach([this]()
	{
		if (ExceptionHandler.IsValid())
		{
			ExpectNoException();
		}
	});

	Describe(TEXT("GraphEdgeScripting"), [this]()
	{
		It(TEXT("preserves Blueprint signatures and exposes boolean subsystem operations"), [this]()
		{
			for (FName FunctionName : {FName("ValidateEdge"), FName("TryAddEdge")})
			{
				const UFunction* GraphFunction = UPCGGraph::StaticClass()->FindFunctionByName(FunctionName);
				const UFunction* ScriptFunction = UPCGEditorSubsystem::StaticClass()->FindFunctionByName(FunctionName);
				TestNotNull(TEXT("Graph function"), GraphFunction);
				TestNotNull(TEXT("Subsystem function"), ScriptFunction);
				if (GraphFunction == nullptr || ScriptFunction == nullptr)
				{
					return;
				}

				TestTrue(TEXT("Graph function remains Blueprint callable"), GraphFunction->HasAnyFunctionFlags(FUNC_BlueprintCallable));
				TestTrue(TEXT("Graph function is hidden from Python"), GraphFunction->HasMetaData("ScriptNoExport"));
				TestNotNull(TEXT("Graph function still returns an enum"), CastField<FEnumProperty>(GraphFunction->GetReturnProperty()));
				TestNotNull(TEXT("Graph function retains its reason output"), FindFProperty<FTextProperty>(GraphFunction, "OutReason"));
				TestTrue(TEXT("Subsystem function is Python callable"), ScriptFunction->HasMetaData("PythonCallable"));
				TestNotNull(TEXT("Subsystem function returns a bool"), CastField<FBoolProperty>(ScriptFunction->GetReturnProperty()));
				TestNull(TEXT("Subsystem function has no reason output"), FindFProperty<FProperty>(ScriptFunction, "OutReason"));
			}
		});

		It(TEXT("validates without mutation and adds an edge idempotently without a result check"), [this]()
		{
			UPCGGraph* Graph = PCGEditorScriptingTest::MakeTransientGraph();
			UPCGAttributeNoiseSettings* Settings = nullptr;
			UPCGNode* From = Graph->AddNodeOfType(Settings);
			UPCGNode* To = Graph->AddNodeOfType(Settings);
			TestNotNull(TEXT("Source node"), From);
			TestNotNull(TEXT("Destination node"), To);
			if (From == nullptr || To == nullptr)
			{
				return;
			}

			UPCGEditorSubsystem& Subsystem = PCGEditorScriptingTest::GetSubsystem();
			TestTrue(TEXT("Valid connection"), Subsystem.ValidateEdge(From, "Out", To, "In"));
			TestTrue(TEXT("Validation leaves the graph unchanged"), Graph->GetAllEdges().IsEmpty());

			ExceptionHandler->CaptureErrorsIn([this, &Subsystem, From, To]()
			{
				TestTrue(TEXT("Addition succeeds"), Subsystem.TryAddEdge(From, "Out", To, "In"));
				TestTrue(TEXT("Duplicate succeeds"), Subsystem.TryAddEdge(From, "Out", To, "In"));
			});

			ExpectNoException();
			TestEqual(TEXT("Exactly one edge"), Graph->GetAllEdges().Num(), 1);
			TestFalse(TEXT("Reverse edge would create a cycle"), Subsystem.ValidateEdge(To, "Out", From, "In"));
		});

		It(TEXT("raises the rejection reason and preserves existing edges"), [this]()
		{
			UPCGGraph* Graph = PCGEditorScriptingTest::MakeTransientGraph();
			UPCGAttributeNoiseSettings* Settings = nullptr;
			UPCGNode* From = Graph->AddNodeOfType(Settings);
			UPCGNode* To = Graph->AddNodeOfType(Settings);
			TestNotNull(TEXT("Source node"), From);
			TestNotNull(TEXT("Destination node"), To);
			if (From == nullptr || To == nullptr)
			{
				return;
			}

			UPCGEditorSubsystem& Subsystem = PCGEditorScriptingTest::GetSubsystem();
			TestTrue(TEXT("Initial edge succeeds"), Subsystem.TryAddEdge(From, "Out", To, "In"));
			const TArray<UPCGEdge*> OriginalEdges = Graph->GetAllEdges();
			ExceptionHandler->CaptureErrorsIn([this, &Subsystem, From, To]()
			{
				TestFalse(TEXT("Rejected addition"), Subsystem.TryAddEdge(From, "Missing", To, "In"));
			});

			ExpectExceptionContains(TEXT("Missing"));
			TestTrue(TEXT("Rejected connection preserves edges"), Graph->GetAllEdges() == OriginalEdges);
		});

		It(TEXT("raises for invalid validation arguments"), [this]()
		{
			UPCGEditorSubsystem& Subsystem = PCGEditorScriptingTest::GetSubsystem();
			ExceptionHandler->CaptureErrorsIn([this, &Subsystem]()
			{
				TestFalse(TEXT("Invalid source"), Subsystem.ValidateEdge(nullptr, "Out", nullptr, "In"));
			});

			ExpectExceptionContains(TEXT("source node"));
		});
	});

	Describe(TEXT("AutomaticRegeneration"), [this]()
	{
		It(TEXT("defers ordinary graph edits without an open graph editor and resumes once"), [this]()
		{
			UPCGEditorSubsystem& Subsystem = PCGEditorScriptingTest::GetSubsystem();
			TStrongObjectPtr<UPCGGraph> Graph(PCGEditorScriptingTest::MakeTransientGraph());
			int32 NotificationCount = 0;
			const FDelegateHandle Handle = Graph->OnGraphChangedDelegate.AddLambda(
				[&NotificationCount](UPCGGraphInterface*, EPCGChangeType)
				{
					++NotificationCount;
				});

			TestFalse(TEXT("Initially running"), Subsystem.IsGraphAutomaticRegenerationPaused(Graph.Get()));
			Subsystem.SetGraphAutomaticRegenerationPaused(Graph.Get(), true);
			Subsystem.SetGraphAutomaticRegenerationPaused(Graph.Get(), true);
			TestTrue(TEXT("Toolbar state is paused"), Graph->NotificationsForEditorArePausedByUser());

			UPCGSettings* Settings = nullptr;
			UPCGNode* Node = Graph->AddNodeOfType(UPCGAttributeNoiseSettings::StaticClass(), Settings);
			TestNotNull(TEXT("Added node while paused"), Node);
			if (Node == nullptr)
			{
				Graph->OnGraphChangedDelegate.Remove(Handle);
				Subsystem.SetGraphAutomaticRegenerationPaused(Graph.Get(), false);
				return;
			}

			Graph->RemoveNode(Node);
			TestEqual(TEXT("Edits are deferred"), NotificationCount, 0);
			TestTrue(TEXT("Edits preserve pause state"), Subsystem.IsGraphAutomaticRegenerationPaused(Graph.Get()));

			Subsystem.SetGraphAutomaticRegenerationPaused(Graph.Get(), false);
			TestFalse(TEXT("Toolbar state is resumed"), Graph->NotificationsForEditorArePausedByUser());
			TestFalse(TEXT("Notifications are enabled"), Graph->AreNotificationsForEditorDisabled());
			TestEqual(TEXT("One accumulated notification"), NotificationCount, 1);

			Subsystem.SetGraphAutomaticRegenerationPaused(Graph.Get(), false);
			TestEqual(TEXT("Repeated resume has no effect"), NotificationCount, 1);

			Subsystem.SetGraphAutomaticRegenerationPaused(Graph.Get(), true);
			Graph->ForceNotificationForEditor(EPCGChangeType::ExternalModification);
			TestEqual(TEXT("Explicit force still broadcasts while paused"), NotificationCount, 2);
			TestTrue(TEXT("Explicit force preserves pause state"), Subsystem.IsGraphAutomaticRegenerationPaused(Graph.Get()));
			Subsystem.SetGraphAutomaticRegenerationPaused(Graph.Get(), false);
			Graph->OnGraphChangedDelegate.Remove(Handle);
		});

		It(TEXT("preserves other notification suppression and shares toolbar changes"), [this]()
		{
			UPCGEditorSubsystem& Subsystem = PCGEditorScriptingTest::GetSubsystem();
			TStrongObjectPtr<UPCGGraph> Graph(PCGEditorScriptingTest::MakeTransientGraph());
			Graph->DisableNotificationsForEditor();
			TestFalse(TEXT("Temporary suppression is not user pause"), Subsystem.IsGraphAutomaticRegenerationPaused(Graph.Get()));
			Subsystem.SetGraphAutomaticRegenerationPaused(Graph.Get(), false);
			TestTrue(TEXT("Resume preserves existing suppression"), Graph->AreNotificationsForEditorDisabled());

			Subsystem.SetGraphAutomaticRegenerationPaused(Graph.Get(), true);
			Subsystem.SetGraphAutomaticRegenerationPaused(Graph.Get(), false);
			TestTrue(TEXT("Pause and resume preserve existing suppression"), Graph->AreNotificationsForEditorDisabled());
			Graph->EnableNotificationsForEditor();
			TestFalse(TEXT("Suppression remains balanced"), Graph->AreNotificationsForEditorDisabled());

			Graph->ToggleUserPausedNotificationsForEditor();
			TestTrue(TEXT("Query sees toolbar pause"), Subsystem.IsGraphAutomaticRegenerationPaused(Graph.Get()));
			Subsystem.SetGraphAutomaticRegenerationPaused(Graph.Get(), false);
			TestFalse(TEXT("Scripting resumes toolbar pause"), Graph->NotificationsForEditorArePausedByUser());
		});

		It(TEXT("rejects a null graph when setting pause"), [this]()
		{
			ExceptionHandler->CaptureErrorsIn([]()
			{
				PCGEditorScriptingTest::GetSubsystem().SetGraphAutomaticRegenerationPaused(nullptr, true);
			});

			ExpectExceptionContains(TEXT("Graph not found"));
		});

		It(TEXT("rejects a null graph when querying pause"), [this]()
		{
			ExceptionHandler->CaptureErrorsIn([this]()
			{
				TestFalse(TEXT("Invalid graph returns false"), PCGEditorScriptingTest::GetSubsystem().IsGraphAutomaticRegenerationPaused(nullptr));
			});

			ExpectExceptionContains(TEXT("Graph not found"));
		});
	});

	Describe(TEXT("SubsystemIntegration"), [this]()
	{
		It(TEXT("resolves the live subsystem and executes registered tools"), [this]()
		{
			UPCGEditorSubsystem& Subsystem = PCGEditorScriptingTest::GetSubsystem();
			TestTrue(TEXT("Uses instance dispatch"), Subsystem.UsesInstanceDispatch());
			TestEqual(TEXT("Dispatch target"), Subsystem.ResolveToolDispatchTarget(), static_cast<UObject*>(&Subsystem));

			UE::ToolsetRegistry::FToolsetRegistry* Registry = UE::ToolsetRegistry::FToolsetRegistry::Get();
			TestNotNull(TEXT("Registry"), Registry);
			if (Registry == nullptr)
			{
				return;
			}

			TFuture<TValueOrError<FString, FString>> Result = Registry->ExecuteTool(
				UE::ToolsetRegistry::FToolDescriptor{TEXT("PCGEditor.PCGEditorSubsystem"), TEXT("ListNativeNodes")}, TEXT("{}"));
			TestTrue(TEXT("Read operation completes synchronously"), Result.IsReady());
			if (!Result.IsReady())
			{
				return;
			}

			TValueOrError<FString, FString> Value = Result.Get();
			TestTrue(TEXT("Registry dispatch succeeds"), Value.HasValue());
			if (Value.HasValue())
			{
				TestTrue(TEXT("Returns node catalogue"), Value.GetValue().Contains(TEXT("Attribute Noise")));
			}
		});


		It(TEXT("preserves legacy MCP dispatch when the adapter plugin is loaded"), [this]()
		{
			if (!FModuleManager::Get().IsModuleLoaded(TEXT("PCGToolset")))
			{
				AddInfo(TEXT("PCGToolset is not loaded; canonical subsystem tests run independently."));
				return;
			}

			UClass* AdapterClass = FindObject<UClass>(nullptr, TEXT("/Script/PCGToolset.PCGToolset"));
			TestNotNull(TEXT("Adapter class"), AdapterClass);
			if (AdapterClass == nullptr)
			{
				return;
			}

			UE::ToolsetRegistry::FToolsetRegistry* Registry = UE::ToolsetRegistry::FToolsetRegistry::Get();
			TestNotNull(TEXT("Registry"), Registry);
			if (Registry == nullptr)
			{
				return;
			}

			TFuture<TValueOrError<FString, FString>> Result = Registry->ExecuteTool(
				UE::ToolsetRegistry::FToolDescriptor{TEXT("PCGToolset.PCGToolset"), TEXT("ListNativeNodes")}, TEXT("{}"));
			TestTrue(TEXT("Adapter call completes"), Result.IsReady());
			if (!Result.IsReady())
			{
				return;
			}

			TValueOrError<FString, FString> Value = Result.Get();
			TestTrue(TEXT("Adapter dispatch succeeds"), Value.HasValue());
			if (Value.HasValue())
			{
				TestTrue(TEXT("Adapter returns node catalogue"), Value.GetValue().Contains(TEXT("Attribute Noise")));
			}

			const UFunction* Function = AdapterClass->FindFunctionByName(TEXT("ListNativeNodes"));
			TestNotNull(TEXT("Adapter function"), Function);
			if (Function == nullptr)
			{
				return;
			}

			TestFalse(TEXT("Adapter is not exposed to Python"), Function->HasMetaData(TEXT("PythonCallable")));
			TestTrue(TEXT("Adapter remains an MCP tool"), Function->HasMetaData(TEXT("AICallable")));
		});

		It(TEXT("keeps execution messages internal to Blueprint while retaining async Value"), [this]()
		{
			UScriptStruct* MessageType = FPCGNodeExecutionMessage::StaticStruct();
			TestFalse(TEXT("Hidden from Blueprint variable selection"), UEdGraphSchema_K2::IsAllowableBlueprintVariableType(MessageType, false));
			TestTrue(TEXT("Allowed for internal Blueprint use"), UEdGraphSchema_K2::IsAllowableBlueprintVariableType(MessageType, true));
		});
	});

	Describe(TEXT("CreateGraph"), [this]()
	{
		It(TEXT("creates an unsaved asset at the requested path"), [this]()
		{
			FTestAssetSandbox Sandbox(TEXT("PCGEditorScriptingTest"));
			UPCGGraph* Graph = nullptr;
			ExceptionHandler->CaptureErrorsIn([&]()
			{
				Graph = PCGEditorScriptingTest::GetSubsystem().CreateGraph(TEXT("AutoTestCreate"), Sandbox.Folder());
			});
			TestNotNull(TEXT("Graph created"), Graph);
			if (Graph == nullptr)
			{
				return;
			}

			if (Graph)
			{
				TestEqual(TEXT("Asset name"), Graph->GetName(), TEXT("AutoTestCreate"));
			}
		});
	});

	Describe(TEXT("GetGraphStructure"), [this]()
	{
		It(TEXT("reflects nodes and edges added through the PCG graph API"), [this]()
		{
			UPCGGraph* Graph = PCGEditorScriptingTest::MakeTransientGraph(TEXT("StructureGraph"));
			Graph->Description = FText::FromString(TEXT("test desc"));

			UPCGSettings* IgnoredA = nullptr;
			UPCGSettings* IgnoredB = nullptr;
			UPCGNode* NodeA = Graph->AddNodeOfType(UPCGAttributeNoiseSettings::StaticClass(), IgnoredA);
			UPCGNode* NodeB = Graph->AddNodeOfType(UPCGAttributeNoiseSettings::StaticClass(), IgnoredB);
			TestNotNull(TEXT("NodeA added"), NodeA);
			if (NodeA == nullptr)
			{
				return;
			}

			TestNotNull(TEXT("NodeB added"), NodeB);
			if (NodeA == nullptr || NodeB == nullptr)
			{
				return;
			}
			NodeA->Rename(TEXT("NodeA"));
			NodeB->Rename(TEXT("NodeB"));

			const TArray<FPCGPinProperties> Outputs = NodeA->OutputPinProperties();
			const TArray<FPCGPinProperties> Inputs = NodeB->InputPinProperties();
			if (!TestTrue(TEXT("NodeA has output pins"), Outputs.Num() > 0) ||
				!TestTrue(TEXT("NodeB has input pins"), Inputs.Num() > 0))
			{
				return;
			}
			const FName OutLabel = Outputs[0].Label;
			const FName InLabel = Inputs[0].Label;
			/* AddLabeledEdge's bool return reports "broke incompatible edges", not success â€”
			 * verify by inspecting the destination pin instead.
			 */
			Graph->AddLabeledEdge(NodeA, OutLabel, NodeB, InLabel);
			const UPCGPin* DestPin = NodeB->GetInputPin(InLabel);
			if (!TestTrue(TEXT("Destination pin connected"), DestPin && DestPin->IsConnected()))
			{
				return;
			}

			FPCGGraphStructure Structure;
			ExceptionHandler->CaptureErrorsIn([&]()
			{
				Structure = PCGEditorScriptingTest::GetSubsystem().GetGraphStructure(Graph);
			});

			TestEqual(TEXT("Name"), Structure.Name, TEXT("StructureGraph"));
			TestEqual(TEXT("Description"), Structure.Description, TEXT("test desc"));

			// Two user nodes plus the synthetic Input/Output nodes.
			TestEqual(TEXT("Nodes count"), Structure.Nodes.Num(), 4);
			const auto HasNode = [&](const FString& Name)
			{
				return Structure.Nodes.ContainsByPredicate(
					[&](const FPCGNodeInfo& Info) { return Info.Name == Name; });
			};
			TestTrue(TEXT("NodeA reported"), HasNode(TEXT("NodeA")));
			TestTrue(TEXT("NodeB reported"), HasNode(TEXT("NodeB")));

			TestEqual(TEXT("Edge count"), Structure.Edges.Num(), 1);
			if (Structure.Edges.Num() == 1)
			{
				const FPCGEdgeInfo& Edge = Structure.Edges[0];
				TestEqual(TEXT("Edge.SrcNode"), Edge.SrcNode, TEXT("NodeA"));
				TestEqual(TEXT("Edge.DestNode"), Edge.DestNode, TEXT("NodeB"));
				TestEqual(TEXT("Edge.SrcPin"), Edge.SrcPin, OutLabel.ToString());
				TestEqual(TEXT("Edge.DestPin"), Edge.DestPin, InLabel.ToString());
			}
		});
	});

	Describe(TEXT("SetGraphParams"), [this]()
	{
		It(TEXT("adds a parameter to the graph's user-parameters bag"), [this]()
		{
			UPCGGraph* Graph = PCGEditorScriptingTest::MakeTransientGraph();

			FPCGParamDefinition Density;
			Density.Name = TEXT("Density");
			Density.Type = EPCGMetadataTypes::Float;
			Density.Description = TEXT("density factor");

			ExceptionHandler->CaptureErrorsIn([&]()
			{
				PCGEditorScriptingTest::GetSubsystem().SetGraphParams(Graph, {Density});
			});

			const FInstancedPropertyBag* Bag = Graph->GetUserParametersStruct();
			TestNotNull(TEXT("Graph has a user-parameters bag"), Bag);
			if (Bag == nullptr)
			{
				return;
			}

			{
				TestNotNull(TEXT("Density param exists in bag"),
					Bag->FindPropertyDescByName(FName(TEXT("Density"))));
			}
		});

	});

	Describe(TEXT("SetGraphParams serialization"), [this]()
	{
		It(TEXT("preserves the property bag type and values across serialization"), [this]()
		{
			UPCGGraph* Graph = PCGEditorScriptingTest::MakeTransientGraph();

			FPCGParamDefinition Actors;
			Actors.Name = "Actor";
			Actors.Type = EPCGMetadataTypes::SoftObjectPath;
			Actors.ContainerType = EPropertyBagContainerType::Array;

			FPCGParamDefinition ScalarControl;
			ScalarControl.Name = "ScalarControl";
			ScalarControl.Type = EPCGMetadataTypes::Double;
			ScalarControl.DefaultValueJson = TEXT("1.0");

			ExceptionHandler->CaptureErrorsIn([Graph, &Actors, &ScalarControl]()
			{
				PCGEditorScriptingTest::GetSubsystem().SetGraphParams(Graph, {Actors, ScalarControl});
			});
			if (!ExceptionHandler->GetException().IsEmpty())
			{
				return;
			}

			FInstancedPropertyBag SourceBag = *Graph->GetUserParametersStruct();
			TArray<uint8> Bytes;
			FObjectWriter Writer(Bytes);
			SourceBag.Serialize(Writer);

			FObjectReader Reader(Bytes);
			Reader.SetCustomVersions(Writer.GetCustomVersions());
			FInstancedPropertyBag RestoredBag;
			RestoredBag.Serialize(Reader);

			TestTrue(TEXT("Property bag type survives serialization"), RestoredBag.GetPropertyBagStruct() == SourceBag.GetPropertyBagStruct());
			TestTrue(TEXT("Parameter values survive serialization"), RestoredBag.Identical(&SourceBag, 0));
		});
	});

	Describe(TEXT("RemoveGraphParams"), [this]()
	{
		It(TEXT("removes a parameter from the graph's user-parameters bag"), [this]()
		{
			UPCGGraph* Graph = PCGEditorScriptingTest::MakeTransientGraph();

			FPCGParamDefinition Density;
			Density.Name = TEXT("Density");
			Density.Type = EPCGMetadataTypes::Float;
			ExceptionHandler->CaptureErrorsIn([&]()
			{
				PCGEditorScriptingTest::GetSubsystem().SetGraphParams(Graph, {Density});
			});

			ExceptionHandler->CaptureErrorsIn([&]()
			{
				PCGEditorScriptingTest::GetSubsystem().RemoveGraphParams(Graph, {FName(TEXT("Density"))});
			});

			const FInstancedPropertyBag* Bag = Graph->GetUserParametersStruct();
			TestNotNull(TEXT("Graph has a user-parameters bag"), Bag);
			if (Bag == nullptr)
			{
				return;
			}

			{
				TestNull(TEXT("Density param removed from bag"),
					Bag->FindPropertyDescByName(FName(TEXT("Density"))));
			}
		});

	});

	Describe(TEXT("GetGraphSchema"), [this]()
	{
		It(TEXT("reports authored parameter defaults using their toolset JSON representations"), [this]()
		{
			UPCGGraph* Graph = PCGEditorScriptingTest::MakeTransientGraph();
			TArray<FPCGParamDefinition> Params;
			const auto AddParam = [&Params](FName Name, EPCGMetadataTypes Type, const FString& DefaultValueJson)
			{
				FPCGParamDefinition& Param = Params.AddDefaulted_GetRef();
				Param.Name = Name;
				Param.Type = Type;
				Param.Description = TEXT("Authored parameter");
				Param.DefaultValueJson = DefaultValueJson;
			};
			AddParam("Width", EPCGMetadataTypes::Integer32, TEXT("10"));
			AddParam("Density", EPCGMetadataTypes::Double, TEXT("8.5"));
			AddParam("Enabled", EPCGMetadataTypes::Boolean, TEXT("true"));
			AddParam("Label", EPCGMetadataTypes::String, TEXT("\"House\""));
			AddParam("Offset", EPCGMetadataTypes::Vector, TEXT("{\"x\":10,\"y\":8,\"z\":5}"));
			AddParam("Weights", EPCGMetadataTypes::Double, TEXT("[1.5,2.5]"));
			Params.Last().ContainerType = EPropertyBagContainerType::Array;

			FPCGGraphSchema Schema;
			ExceptionHandler->CaptureErrorsIn([Graph, &Params, &Schema]()
			{
				PCGEditorScriptingTest::GetSubsystem().SetGraphParams(Graph, Params);
				Schema = PCGEditorScriptingTest::GetSubsystem().GetGraphSchema(Graph);
			});

			TSharedPtr<FJsonObject> Properties;
			FJsonSerializer::Deserialize(TJsonReaderFactory<>::Create(Schema.GraphParamsSchema), Properties);
			TestNotNull(TEXT("Parameter schema is valid JSON"), Properties.Get());
			if (Properties == nullptr)
			{
				return;
			}

			for (const FPCGParamDefinition& Param : Params)
			{
				const TSharedPtr<FJsonObject>* PropertySchema = nullptr;
				Properties->TryGetObjectField(Param.Name.ToString(), PropertySchema);
				TestNotNull(*Param.Name.ToString(), PropertySchema);
				if (PropertySchema == nullptr || *PropertySchema == nullptr)
				{
					continue;
				}

				TestEqual(TEXT("Description preserved"), (*PropertySchema)->GetStringField(TEXT("description")), Param.Description);
				TArray<TSharedPtr<FJsonValue>> ExpectedValues;
				FJsonSerializer::Deserialize(TJsonReaderFactory<>::Create(TEXT("[") + Param.DefaultValueJson + TEXT("]")), ExpectedValues);
				const TSharedPtr<FJsonValue> Expected = ExpectedValues.Num() == 1 ? ExpectedValues[0] : nullptr;
				const TSharedPtr<FJsonValue> Actual = (*PropertySchema)->TryGetField(TEXT("default"));
				TestNotNull(TEXT("Expected default"), Expected.Get());
				TestNotNull(TEXT("Reported default"), Actual.Get());
				if (Expected == nullptr || Actual == nullptr)
				{
					continue;
				}

				TestTrue(*FString::Printf(TEXT("%s default matches its authored value"), *Param.Name.ToString()), FJsonValue::CompareEqual(*Actual, *Expected));
			}
		});

		It(TEXT("reads current values independently for graphs sharing a parameter bag type"), [this]()
		{
			UPCGGraph* Graph = PCGEditorScriptingTest::MakeTransientGraph();
			UPCGGraph* OtherGraph = PCGEditorScriptingTest::MakeTransientGraph();
			FInstancedPropertyBag* Bag = Graph->GetMutableUserParametersStruct_Unsafe();
			FInstancedPropertyBag* OtherBag = OtherGraph->GetMutableUserParametersStruct_Unsafe();
			TestNotNull(TEXT("Graph parameters"), Bag);
			TestNotNull(TEXT("Other graph parameters"), OtherBag);
			if (Bag == nullptr || OtherBag == nullptr)
			{
				return;
			}

			Bag->AddProperty("Width", EPropertyBagPropertyType::Int32);
			Bag->SetValueInt32("Width", 10);
			*OtherBag = *Bag;
			OtherBag->SetValueInt32("Width", 25);
			TestTrue(TEXT("Graphs share their parameter bag type"), Bag->GetPropertyBagStruct() == OtherBag->GetPropertyBagStruct());

			const auto CheckWidth = [this](const UPCGGraph* TargetGraph, double ExpectedWidth)
			{
				FPCGGraphSchema Schema;
				ExceptionHandler->CaptureErrorsIn([TargetGraph, &Schema]()
				{
					Schema = PCGEditorScriptingTest::GetSubsystem().GetGraphSchema(TargetGraph);
				});

				TSharedPtr<FJsonObject> Properties;
				FJsonSerializer::Deserialize(TJsonReaderFactory<>::Create(Schema.GraphParamsSchema), Properties);
				TestNotNull(TEXT("Parameter schema"), Properties.Get());
				if (Properties == nullptr)
				{
					return;
				}

				const TSharedPtr<FJsonObject>* WidthSchema = nullptr;
				Properties->TryGetObjectField(TEXT("Width"), WidthSchema);
				TestNotNull(TEXT("Width schema"), WidthSchema);
				if (WidthSchema == nullptr || *WidthSchema == nullptr)
				{
					return;
				}

				double Width = 0.0;
				TestTrue(TEXT("Numeric default exists"), (*WidthSchema)->TryGetNumberField(TEXT("default"), Width));
				TestEqual(TEXT("Current graph value"), Width, ExpectedWidth);
			};
			CheckWidth(Graph, 10.0);
			CheckWidth(OtherGraph, 25.0);
			Bag->SetValueInt32("Width", 42);
			CheckWidth(Graph, 42.0);
			CheckWidth(OtherGraph, 25.0);
		});

		It(TEXT("returns the graph name"), [this]()
		{
			UPCGGraph* Graph = PCGEditorScriptingTest::MakeTransientGraph(TEXT("SchemaGraph"));

			FPCGGraphSchema Schema;
			ExceptionHandler->CaptureErrorsIn([&]()
			{
				Schema = PCGEditorScriptingTest::GetSubsystem().GetGraphSchema(Graph);
			});
			TestEqual(TEXT("Name"), Schema.Name, TEXT("SchemaGraph"));
		});
	});

	Describe(TEXT("GetGraphDescription"), [this]()
	{
		It(TEXT("returns the graph's description"), [this]()
		{
			UPCGGraph* Graph = PCGEditorScriptingTest::MakeTransientGraph();
			Graph->Description = FText::FromString(TEXT("hello-desc"));

			FString Description;
			ExceptionHandler->CaptureErrorsIn([&]()
			{
				Description = PCGEditorScriptingTest::GetSubsystem().GetGraphDescription(Graph);
			});
			TestEqual(TEXT("Description"), Description, TEXT("hello-desc"));
		});
	});

	Describe(TEXT("SetGraphDescription"), [this]()
	{
		It(TEXT("updates the graph description"), [this]()
		{
			UPCGGraph* Graph = PCGEditorScriptingTest::MakeTransientGraph();

			ExceptionHandler->CaptureErrorsIn([&]()
			{
				PCGEditorScriptingTest::GetSubsystem().SetGraphDescription(Graph, TEXT("hello"));
			});

			TestEqual(TEXT("Description applied"), Graph->Description.ToString(), TEXT("hello"));
		});
	});

	Describe(TEXT("ListAvailableSubgraphs"), [this]()
	{
		It(TEXT("returns paths that resolve to UPCGGraph assets"), [this]()
		{
			TArray<FString> Subgraphs;
			ExceptionHandler->CaptureErrorsIn([&]()
			{
				Subgraphs = PCGEditorScriptingTest::GetSubsystem().ListAvailableSubgraphs({FName("/PCGPrimitives/Primitives")});
			});

			/* In a bare test environment the list is often empty; the loop earns its keep
			 * when subgraphs are configured (CI with content, project-level test).
			 */
			const IAssetRegistry& Registry =
				FModuleManager::LoadModuleChecked<FAssetRegistryModule>("AssetRegistry").Get();
			const FTopLevelAssetPath GraphClass = UPCGGraph::StaticClass()->GetClassPathName();
			for (const FString& Path : Subgraphs)
			{
				const FAssetData Data = Registry.GetAssetByObjectPath(FSoftObjectPath(Path));
				TestEqual(*FString::Printf(TEXT("'%s' asset class"), *Path),
					Data.AssetClassPath, GraphClass);
			}
		});
	});
}

#endif  // WITH_DEV_AUTOMATION_TESTS
