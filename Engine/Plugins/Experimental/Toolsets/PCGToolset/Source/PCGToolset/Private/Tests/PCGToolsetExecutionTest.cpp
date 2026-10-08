// Copyright Epic Games, Inc. All Rights Reserved.

#include "Editor.h"
#include "EngineUtils.h"
#include "PCGComponent.h"
#include "PCGGraph.h"
#include "PCGGraphExecutionInspection.h"
#include "PCGNode.h"
#include "PCGPin.h"
#include "PCGSettings.h"
#include "PCGToolset.h"
#include "PCGToolsetCustomTypes.h"
#include "PCGVolume.h"
#include "Containers/Array.h"
#include "Containers/Map.h"
#include "Containers/Ticker.h"
#include "Containers/UnrealString.h"
#include "Data/PCGTextureData.h"
#include "Elements/PCGAttributeNoise.h"
#include "Elements/PCGCreatePointsGrid.h"
#include "Engine/World.h"
#include "Graph/PCGStackContext.h"
#include "Misc/App.h"
#include "Misc/AutomationTest.h"
#include "RuntimeGen/PCGRuntimeGenExecutionSource.h"
#include "RuntimeGen/PCGRuntimeGenScheduler.h"
#include "Subsystems/PCGSubsystem.h"
#include "Tests/PCGToolsetTestFixture.h"
#include "UObject/Class.h"
#include "UObject/StrongObjectPtr.h"
#include "UObject/UnrealType.h"
#include "RuntimeGen/SchedulingPolicies/PCGSchedulingPolicyDistanceAndDirection.h"

#if WITH_DEV_AUTOMATION_TESTS

namespace ExecutionTestHelpers
{
	// Drives the editor world + core ticker until Result->bIsComplete or timeout.
	bool WaitForAsyncResult(UAsyncFunctionResult* Result, UWorld* World, double TimeoutSec = 30.0)
	{
		if (!Result)
		{
			return false;
		}
		const double StartTime = FPlatformTime::Seconds();
		constexpr float DeltaTime = 1.0f / 30.0f;
		while (!Result->bIsComplete)
		{
			FTSTicker::GetCoreTicker().Tick(DeltaTime);
			if (World)
			{
				World->Tick(LEVELTICK_All, DeltaTime);
			}
			if (FPlatformTime::Seconds() - StartTime > TimeoutSec)
			{
				return false;
			}
		}
		return true;
	}

	/* GetNodeDataView serializes per-element fields as "element_0", "element_1", ... so the
	 * number of elements equals the count of those keys.
	 */
	int32 CountElementKeys(const FString& Json)
	{
		int32 Count = 0;
		int32 SearchIdx = 0;
		const FString Marker = TEXT("\"element_");
		while ((SearchIdx = Json.Find(Marker, ESearchCase::CaseSensitive,
			ESearchDir::FromStart, SearchIdx)) != INDEX_NONE)
		{
			++Count;
			SearchIdx += Marker.Len();
		}
		return Count;
	}
}

BEGIN_DEFINE_SPEC(FPCGToolsetExecutionSpec, "AIAssistant.Toolsets.PCGToolset.Execution",
	PCGToolsetTest::Flags)
	PCG_TEST_EXCEPTION_HELPERS()

	TStrongObjectPtr<UWorld> World;
	TStrongObjectPtr<UPCGGraph> Graph;
	TStrongObjectPtr<UPCGNode> GridNode;
	TStrongObjectPtr<UPCGNode> NoiseNode;
	TStrongObjectPtr<APCGVolume> Volume;
END_DEFINE_SPEC(FPCGToolsetExecutionSpec)

void FPCGToolsetExecutionSpec::Define()
{
	BeforeEach([this]()
	{
		ExceptionHandler = MakeUnique<UE::ToolsetRegistry::FToolCallExceptionHandler>();
		World.Reset(GEditor ? GEditor->GetEditorWorldContext(/*bEnsureIsGWorld=*/true).World() : nullptr);
		if (!World)
		{
			return;
		}

		// Destroy() is async, so leftovers from prior runs can still be in the world here.
		for (TActorIterator<APCGVolume> It(World.Get()); It; ++It)
		{
			It->Destroy();
		}

		Graph.Reset(NewObject<UPCGGraph>(GetTransientPackage()));

		/* CreatePointsGrid -> AttributeNoise -> Output. Extents are half-widths
		 * (PointCount = 2*GridExtents/CellSize per axis), so this yields 2x2x1 = 4 points.
		 * AttributeNoise preserves point count, so we can pin that invariant downstream.
		 */
		UPCGSettings* GridSettingsObj = nullptr;
		GridNode.Reset(Graph->AddNodeOfType(UPCGCreatePointsGridSettings::StaticClass(), GridSettingsObj));
		if (UPCGCreatePointsGridSettings* GridSettings = Cast<UPCGCreatePointsGridSettings>(GridSettingsObj))
		{
			GridSettings->GridExtents = FVector(100.0, 100.0, 50.0);
			GridSettings->CellSize = FVector(100.0, 100.0, 100.0);
			GridSettings->bCullPointsOutsideVolume = false;
		}

		UPCGSettings* NoiseSettingsObj = nullptr;
		NoiseNode.Reset(Graph->AddNodeOfType(UPCGAttributeNoiseSettings::StaticClass(), NoiseSettingsObj));

		Graph->AddLabeledEdge(GridNode.Get(), PCGPinConstants::DefaultOutputLabel,
			NoiseNode.Get(), PCGPinConstants::DefaultInputLabel);
		/* OutputNode mirrors the graph's external interface — its input pin uses
		 * DefaultOutputLabel, not DefaultInputLabel.
		 */
		Graph->AddLabeledEdge(NoiseNode.Get(), PCGPinConstants::DefaultOutputLabel,
			Graph->GetOutputNode(), PCGPinConstants::DefaultOutputLabel);

		Volume.Reset(World->SpawnActor<APCGVolume>());
		if (Volume && Volume->PCGComponent)
		{
			Volume->PCGComponent->SetGraphLocal(Graph.Get());
		}
	});

	AfterEach([this]()
	{
		if (Volume)
		{
			Volume->Destroy();
			Volume.Reset();
		}
		GridNode.Reset();
		NoiseNode.Reset();
		Graph.Reset();
		World.Reset();
		if (ExceptionHandler.IsValid())
		{
			ExpectNoException();
		}
	});

	Describe(TEXT("ExecuteGraphInstance"), [this]()
	{
		It(TEXT("runs the volume's graph to completion"), [this]()
		{
			if (!TestNotNull(TEXT("World"), World.Get()) || !TestNotNull(TEXT("Volume"), Volume.Get()))
			{
				return;
			}

			UPCGExecuteGraphInstanceAsyncResult* Result = nullptr;
			ExceptionHandler->CaptureErrorsIn([&]()
			{
				Result = UPCGToolset::ExecuteGraphInstance(Volume.Get());
			});
			if (!TestNotNull(TEXT("AsyncResult"), Result) || !Result)
			{
				return;
			}

			TestTrue(TEXT("Async completed within timeout"), ExecutionTestHelpers::WaitForAsyncResult(Result, World.Get()));
			TestTrue(TEXT("Result marked complete"), Result->bIsComplete);
			TestEqual(TEXT("Result error empty"), Result->Error, FString());
		});

		It(TEXT("populates Value with captured node-level warnings"), [this]()
		{
			if (!TestNotNull(TEXT("World"), World.Get()) ||
				!TestNotNull(TEXT("Volume"), Volume.Get()) ||
				!TestNotNull(TEXT("GridNode"), GridNode.Get()))
			{
				return;
			}

			/* Force the "CellSize must not be less than 0" branch — logs a Warning and returns
			 * success, so the captured message lands in Result->Value.
			 */
			if (UPCGCreatePointsGridSettings* GridSettings =
				Cast<UPCGCreatePointsGridSettings>(GridNode->GetSettings()))
			{
				GridSettings->CellSize = FVector(-1.0, -1.0, -1.0);
			}

			/* We expect a LogPCG warning from CreatePointsGrid, and AddExpectedError alone won't
			 * suppress it cleanly: UE_LOGF(Warning) routes through GWarn (the automation message
			 * filter), which downgrades matching messages to Verbose before forwarding them to
			 * GLog — and PCG's capture device drops anything above Warning, leaving Result->Value
			 * empty. So we detach GWarn for the PCG execution so the warning reaches GLog at
			 * original verbosity (capture works) while the test-event suppression at AddEvent
			 * still consults AddExpectedError and keeps the runner output clean.
			 */
			FFeedbackContext* SavedGWarn = GWarn;
			GWarn = nullptr;
			UPCGExecuteGraphInstanceAsyncResult* Result = UPCGToolset::ExecuteGraphInstance(Volume.Get());
			const bool bCompleted = (Result != nullptr) && ExecutionTestHelpers::WaitForAsyncResult(Result, World.Get());
			GWarn = SavedGWarn;

			if (!TestNotNull(TEXT("AsyncResult"), Result) || !Result)
			{
				return;
			}
			if (!TestTrue(TEXT("Async completed"), bCompleted))
			{
				return;
			}

			TestEqual(TEXT("Result error empty (warnings, not failure)"), Result->Error, FString());
			TestTrue(TEXT("At least one node-level message captured"), Result->Value.Num() > 0);

			const bool bHasWarning = Result->Value.ContainsByPredicate(
				[](const FPCGNodeExecutionMessage& Msg) { return Msg.Severity == TEXT("Warning"); });
			TestTrue(TEXT("Captured at least one Warning entry"), bHasWarning);
		});

		It(TEXT("returns a failed AsyncResult when called with a null volume"), [this]()
		{
			// BeforeEach's spawned volume is unused here — we deliberately probe the null path.
			UPCGExecuteGraphInstanceAsyncResult* Result = nullptr;
			ExceptionHandler->CaptureErrorsIn([&]()
			{
				Result = UPCGToolset::ExecuteGraphInstance(nullptr);
			});
			if (!TestNotNull(TEXT("AsyncResult"), Result) || !Result)
			{
				return;
			}

			/* SetError runs synchronously on the game thread, so completion + Error are populated
			 * before ExecuteGraphInstance returns. No wait needed.
			 */
			TestTrue(TEXT("Result marked complete"), Result->bIsComplete);
			TestFalse(TEXT("Result error populated"), Result->Error.IsEmpty());
			TestTrue(TEXT("Error message mentions PCGVolume"),
				Result->Error.Contains(TEXT("PCGVolume")));
		});
	});

	Describe(TEXT("GetNodeDataView"), [this]()
	{
		It(TEXT("inspects the componentless runtime source through its original component"), [this]()
		{
			TestNotNull(TEXT("Volume"), Volume.Get());
			TestNotNull(TEXT("NoiseNode"), NoiseNode.Get());
			if (Volume.Get() == nullptr || NoiseNode.Get() == nullptr)
			{
				return;
			}

			UPCGComponent* Component = Volume->PCGComponent;
			UPCGSubsystem* Subsystem = UPCGSubsystem::GetInstance(World.Get());
			TestNotNull(TEXT("Component"), Component);
			TestNotNull(TEXT("Subsystem"), Subsystem);
			if (Component == nullptr || Subsystem == nullptr)
			{
				return;
			}

			for (const FName PropertyName : { FName("bOverrideUseActorComponentlessGeneration"), FName("bUseActorComponentlessGeneration") })
			{
				FBoolProperty* Property = FindFProperty<FBoolProperty>(UPCGComponent::StaticClass(), PropertyName);
				TestNotNull(TEXT("Componentless generation property"), Property);
				if (Property == nullptr)
				{
					return;
				}

				Property->SetPropertyValue_InContainer(Component, true);
			}

			// Drain the editor refresh scheduled before switching the component to runtime generation.
			Subsystem->Tick(1.0f / 30.0f);
			Component->GenerationTrigger = EPCGComponentGenerationTrigger::GenerateAtRuntime;
			Component->SetSchedulingPolicyClass(UPCGSchedulingPolicyDistanceAndDirection::StaticClass());
			Subsystem->RegisterOrUpdateExecutionSource(Component);
			const FPCGRuntimeGenScheduler* Scheduler = Subsystem->GetRuntimeGenScheduler();
			TestNotNull(TEXT("Scheduler"), Scheduler);
			if (Scheduler == nullptr)
			{
				return;
			}

			UPCGRuntimeGenExecutionSource* RuntimeSource = Scheduler->GetOriginalRuntimeGenExecutionSource(Component);
			TestNotNull(TEXT("Runtime source"), RuntimeSource);
			if (RuntimeSource == nullptr)
			{
				return;
			}

			FString DataView;
			ExceptionHandler->CaptureErrorsIn([this, Component, &DataView]()
			{
				DataView = UPCGToolset::GetNodeDataView(Component, NoiseNode.Get());
			});

			IPCGGraphExecutionState& RuntimeState = RuntimeSource->GetExecutionState();
			TestTrue(TEXT("Capture requested on runtime source"), RuntimeState.GetInspection().IsInspecting());
			TestFalse(TEXT("Original component inspection is unchanged"), Component->GetExecutionState().GetInspection().IsInspecting());
			TestTrue(TEXT("Status identifies runtime source"), DataView.Contains(RuntimeSource->GetPathName()));

			IPCGGraphExecutionState::FGenerateParams GenerateParams;
			GenerateParams.bEvenIfAlreadyGenerated = true;
			GenerateParams.bGenerateLocalSources = false;
			const FPCGTaskId Task = RuntimeState.Generate(GenerateParams);
			TestTrue(TEXT("Runtime generation scheduled"), Task != InvalidPCGTaskId);
			if (Task == InvalidPCGTaskId)
			{
				return;
			}

			ExceptionHandler->CaptureErrorsIn([this, Component, &DataView]()
			{
				DataView = UPCGToolset::GetNodeDataView(Component, NoiseNode.Get());
			});

			TestTrue(TEXT("Active runtime generation reports pending execution"), DataView.Contains(TEXT("\"execution\"")));
			TestEqual(TEXT("Polling preserves runtime task"), RuntimeState.GetGenerationTaskId(), Task);
			const double StartTime = FPlatformTime::Seconds();
			while (DataView.Contains(TEXT("\"pending\"")) && FPlatformTime::Seconds() - StartTime < 30.0)
			{
				Subsystem->Tick(1.0f / 30.0f);
				ExceptionHandler->CaptureErrorsIn([this, Component, &DataView]()
				{
					DataView = UPCGToolset::GetNodeDataView(Component, NoiseNode.Get());
				});
			}

			TestTrue(TEXT("Runtime generation completed"), RuntimeState.IsGenerated());
			TestEqual(TEXT("Original component returns runtime capture"), ExecutionTestHelpers::CountElementKeys(DataView), 4);
			if (!RuntimeState.IsGenerated() || ExecutionTestHelpers::CountElementKeys(DataView) != 4)
			{
				return;
			}

			Subsystem->RefreshRuntimeGenExecutionSource(RuntimeSource, EPCGChangeType::Node);
			TestTrue(TEXT("Deferred refresh preserves generated state until the scheduler ticks"), RuntimeState.IsGenerated());
			ExceptionHandler->CaptureErrorsIn([this, Component, &DataView]()
			{
				DataView = UPCGToolset::GetNodeDataView(Component, NoiseNode.Get());
			});

			TestTrue(TEXT("Deferred refresh reports pending instead of returning stale capture"), DataView.Contains(TEXT("\"pending\"")));
			TestTrue(TEXT("Deferred refresh reports capture as its reason"), DataView.Contains(TEXT("\"capture\"")));
		});

		It(TEXT("requires an execution source rather than an actor"), [this]()
		{
			TestNotNull(TEXT("Volume"), Volume.Get());
			TestNotNull(TEXT("NoiseNode"), NoiseNode.Get());
			if (Volume.Get() == nullptr || NoiseNode.Get() == nullptr)
			{
				return;
			}

			FString MissingSourceData;
			FString ActorData;
			FString ActorSources;
			AddExpectedErrorPlain(TEXT("ExecutionSource must implement PCGGraphExecutionSource"), EAutomationExpectedErrorFlags::Contains, 3);
			ExceptionHandler->CaptureErrorsIn([this, &MissingSourceData, &ActorData, &ActorSources]()
			{
				MissingSourceData = UPCGToolset::GetNodeDataView(nullptr, NoiseNode.Get());
				ActorData = UPCGToolset::GetNodeDataView(Volume.Get(), NoiseNode.Get());
				ActorSources = UPCGToolset::GetExecutionSources(Volume.Get());
			});

			ExpectExceptionContains(TEXT("ExecutionSource must implement PCGGraphExecutionSource"));
			TestTrue(TEXT("Missing source returns no data"), MissingSourceData.IsEmpty());
			TestTrue(TEXT("Actor returns no data"), ActorData.IsEmpty());
			TestTrue(TEXT("Actor is not accepted as a discovery filter"), ActorSources.IsEmpty());
		});

		It(TEXT("reflects the upstream point count after execution"), [this]()
		{
			TestNotNull(TEXT("World"), World.Get());
			TestNotNull(TEXT("Volume"), Volume.Get());
			TestNotNull(TEXT("NoiseNode"), NoiseNode.Get());
			if (World.Get() == nullptr || Volume.Get() == nullptr || NoiseNode.Get() == nullptr)
			{
				return;
			}

			UPCGComponent* Component = Volume->PCGComponent;
			TestNotNull(TEXT("Component"), Component);
			if (Component == nullptr)
			{
				return;
			}

			/* GetNodeDataView auto-enables inspection on its first call, so an execute-before-
			 * inspection run captures no per-node data. Enable up-front, then a single
			 * execute-then-query is enough.
			 */
			Component->GetExecutionState().GetInspection().EnableInspection();

			UPCGExecuteGraphInstanceAsyncResult* Result = UPCGToolset::ExecuteGraphInstance(Volume.Get());
			TestNotNull(TEXT("AsyncResult"), Result);
			if (Result == nullptr)
			{
				return;
			}

			if (!TestTrue(TEXT("Async completed"), ExecutionTestHelpers::WaitForAsyncResult(Result, World.Get())))
			{
				return;
			}

			FString DataView;
			ExceptionHandler->CaptureErrorsIn([this, Component, &DataView]()
			{
				DataView = UPCGToolset::GetNodeDataView(Component, NoiseNode.Get(), TEXT("Out"),
					/*AttributeName=*/TEXT(""), /*StartIndex=*/0, /*EndIndex=*/-1);
			});

			TestFalse(TEXT("DataView non-empty"), DataView.IsEmpty());
			TestEqual(TEXT("DataView contains exactly 4 element entries"),
				ExecutionTestHelpers::CountElementKeys(DataView), 4);
		});

		It(TEXT("captures on request and polls without rescheduling generation"), [this]()
		{
			TestNotNull(TEXT("World"), World.Get());
			TestNotNull(TEXT("Volume"), Volume.Get());
			TestNotNull(TEXT("NoiseNode"), NoiseNode.Get());
			if (World.Get() == nullptr || Volume.Get() == nullptr || NoiseNode.Get() == nullptr)
			{
				return;
			}

			UPCGComponent* Component = Volume->PCGComponent;
			TestNotNull(TEXT("Component"), Component);
			UPCGSettings* Settings = NoiseNode->GetSettings();
			TestNotNull(TEXT("Settings"), Settings);
			if (Component == nullptr || Settings == nullptr)
			{
				return;
			}

			FString DataView;
			ExceptionHandler->CaptureErrorsIn([this, Component, &DataView]()
			{
				DataView = UPCGToolset::GetNodeDataView(Component, NoiseNode.Get());
			});

			TestTrue(TEXT("First request reports pending capture"), DataView.Contains(TEXT("\"pending\"")));

			const FPCGTaskId GenerationTask = Component->GetExecutionState().GetGenerationTaskId();
			ExceptionHandler->CaptureErrorsIn([this, Component, &DataView]()
			{
				DataView = UPCGToolset::GetNodeDataView(Component, NoiseNode.Get());
			});

			TestTrue(TEXT("Immediate poll remains pending"), DataView.Contains(TEXT("\"pending\"")));
			TestEqual(TEXT("Poll preserves scheduled task"), Component->GetExecutionState().GetGenerationTaskId(), GenerationTask);

			const double StartTime = FPlatformTime::Seconds();
			while (DataView.Contains(TEXT("\"pending\"")) && FPlatformTime::Seconds() - StartTime < 30.0)
			{
				FTSTicker::GetCoreTicker().Tick(1.0f / 30.0f);
				World->Tick(LEVELTICK_All, 1.0f / 30.0f);
				ExceptionHandler->CaptureErrorsIn([this, Component, &DataView]()
				{
					DataView = UPCGToolset::GetNodeDataView(Component, NoiseNode.Get());
				});
			}

			TestEqual(TEXT("Capture returns four points"), ExecutionTestHelpers::CountElementKeys(DataView), 4);
			TestTrue(TEXT("Source inspection enabled"), Component->GetExecutionState().GetInspection().IsInspecting());
			TestTrue(TEXT("Requested node inspection enabled"), Settings->bIsInspecting);
			const uint64 CaptureGeneration = Component->GetExecutionState().GetInspection().GetExecutedStacksGeneration();
			ExceptionHandler->CaptureErrorsIn([this, &DataView, Component]()
			{
				DataView = UPCGToolset::GetNodeDataView(Component, NoiseNode.Get(), TEXT("Out"), TEXT(""), 0, -1);
			});

			TestEqual(TEXT("Cached source returns the same four points"), ExecutionTestHelpers::CountElementKeys(DataView), 4);
			TestEqual(TEXT("Reading cached data does not execute again"),
				Component->GetExecutionState().GetInspection().GetExecutedStacksGeneration(), CaptureGeneration);

			FPCGGraphExecutionInspection& Inspection = Component->GetExecutionState().GetInspection();
			const TSet<FPCGGraphExecutionInspection::FNodeExecutedNotificationData> Stacks = Inspection.GetExecutedNodeStacks(NoiseNode.Get());
			TestEqual(TEXT("One captured invocation"), Stacks.Num(), 1);
			if (Stacks.Num() != 1)
			{
				return;
			}

			const FPCGGraphExecutionInspection::FNodeExecutedNotificationData& CapturedStack = *Stacks.CreateConstIterator();
			FString StackPath;
			CapturedStack.Stack.CreateStackFramePath(StackPath);
			FPCGStack SecondStack = CapturedStack.Stack;
			SecondStack.PushFrame(0);
			Inspection.NotifyNodeExecuted(NoiseNode.Get(), &SecondStack, &CapturedStack.Timer, false);

			ExceptionHandler->CaptureErrorsIn([this, Component, &DataView]()
			{
				DataView = UPCGToolset::GetNodeDataView(Component, NoiseNode.Get());
			});

			TestTrue(TEXT("Multiple invocations require selection"), DataView.Contains(TEXT("\"selection_required\"")));
			ExceptionHandler->CaptureErrorsIn([this, &DataView, Component, &StackPath]()
			{
				DataView = UPCGToolset::GetNodeDataView(Component, NoiseNode.Get(), TEXT("Out"), TEXT(""), 0, -1, StackPath);
			});

			TestEqual(TEXT("Selected invocation returns its data"), ExecutionTestHelpers::CountElementKeys(DataView), 4);

			if (!FApp::CanEverRender())
			{
				FPCGStack QueryStack = CapturedStack.Stack;
				QueryStack.GetStackFramesMutable().Emplace(NoiseNode.Get());
				QueryStack.GetStackFramesMutable().Emplace(NoiseNode->GetOutputPin(TEXT("Out")));
				TSharedPtr<FPCGInspectionData> CachedData = Inspection.GetInspectionDataPtr(QueryStack);
				TestTrue(TEXT("Captured data exists"), CachedData && CachedData->Data);
				if (!CachedData || !CachedData->Data)
				{
					return;
				}

				UPCGTextureData* TextureData = NewObject<UPCGTextureData>();
				TestNotNull(TEXT("TextureData"), TextureData);
				if (TextureData == nullptr)
				{
					return;
				}

				CachedData->Data->TaggedData.Reset();
				CachedData->Data->TaggedData.Emplace_GetRef().Data = TextureData;
				ExceptionHandler->CaptureErrorsIn([this, &DataView, Component, &StackPath]()
				{
					DataView = UPCGToolset::GetNodeDataView(Component, NoiseNode.Get(), TEXT("Out"), TEXT(""), 0, -1, StackPath);
				});

				TestTrue(TEXT("GPU readback without rendering is unavailable"), DataView.Contains(TEXT("rendering is unavailable")));
				TestFalse(TEXT("Unavailable rendering does not attempt readback"), TextureData->IsReadbackComplete());
			}

			Inspection.ClearInspectionData(/*bClearPerNodeExecutionData=*/false);
			ExceptionHandler->CaptureErrorsIn([this, &DataView, Component, &StackPath]()
			{
				DataView = UPCGToolset::GetNodeDataView(Component, NoiseNode.Get(), TEXT("Out"), TEXT(""), 0, -1, StackPath);
			});

			TestTrue(TEXT("Missing cache is unavailable, not empty data"), DataView.Contains(TEXT("\"unavailable\"")));
			TestFalse(TEXT("Missing cache does not cause repeated generation"), Component->GetExecutionState().IsGenerating());
		});

		It(TEXT("rejects a node from a different graph before enabling inspection"), [this]()
		{
			TestNotNull(TEXT("Volume"), Volume.Get());
			if (Volume.Get() == nullptr)
			{
				return;
			}

			UPCGComponent* Component = Volume->PCGComponent;
			TestNotNull(TEXT("Component"), Component);
			if (Component == nullptr)
			{
				return;
			}

			TStrongObjectPtr<UPCGGraph> OtherGraph(NewObject<UPCGGraph>());
			TestNotNull(TEXT("OtherGraph"), OtherGraph.Get());
			if (OtherGraph.Get() == nullptr)
			{
				return;
			}

			FString DataView;
			AddExpectedErrorPlain(TEXT("Node does not belong"));
			ExceptionHandler->CaptureErrorsIn([this, Component, &OtherGraph, &DataView]()
			{
				DataView = UPCGToolset::GetNodeDataView(Component, OtherGraph->GetInputNode());
			});

			ExpectExceptionContains(TEXT("Node does not belong"));
			TestTrue(TEXT("No data on invalid request"), DataView.IsEmpty());
			TestFalse(TEXT("Invalid request does not enable inspection"), Component->GetExecutionState().GetInspection().IsInspecting());
		});
	});
}

#endif  // WITH_DEV_AUTOMATION_TESTS
