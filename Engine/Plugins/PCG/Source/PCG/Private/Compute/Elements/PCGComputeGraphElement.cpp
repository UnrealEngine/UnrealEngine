// Copyright Epic Games, Inc. All Rights Reserved.

#include "Compute/Elements/PCGComputeGraphElement.h"

#include "PCGComponent.h"
#include "PCGGraph.h"
#include "PCGModule.h"
#include "PCGSubsystem.h"
#include "Components/PCGProceduralISMComponent.h"
#include "Compute/PCGComputeCommon.h"
#include "Compute/Data/PCGProxyForGPUData.h"
#include "Compute/DataInterfaces/PCGDataCollectionDataInterface.h"
#include "Elements/PCGStaticMeshSpawnerKernel.h"
#include "Graph/PCGGraphCompiler.h"

#include "ComputeWorkerInterface.h"
#include "ComputeFramework/ComputeFramework.h"
#include "ComputeFramework/ComputeKernelCompileResult.h"
#include "Logging/LogVerbosity.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(PCGComputeGraphElement)

#define LOCTEXT_NAMESPACE "PCGComputeGraphElement"

FPCGComputeGraphContext::~FPCGComputeGraphContext()
{
	if (DataBinding)
	{
		DataBinding->ReleaseTransientResources();
	}

	for (TObjectPtr<UComputeDataProvider> Provider : ComputeGraphInstance.GetDataProviders())
	{
		if (UPCGComputeDataProvider* PCGDataProvider = Cast<UPCGComputeDataProvider>(Provider.Get()))
		{
			PCGDataProvider->ReleaseTransientResources(TEXT("~FPCGComputeGraphContext"));
		}
	}

	if (bComputeGraphInstanceInitialized)
	{
		ComputeGraphInstance.ResetDataProviders();

		// Return instance to pool.
		if (const UPCGGraph* Graph = Stack ? Stack->GetNearestNonInlinedGraphForCurrentFrame() : nullptr; ensure(Graph))
		{
			const UPCGGraph::FComputeGraphInstanceKey Key = { SourceComponent->GetGenerationGridSize(), ComputeGraphIndex };
			Graph->ReturnComputeGraphInstanceToPool(Key, MoveTemp(ComputeGraphInstance));
		}
	}
}

void FPCGComputeGraphContext::AddExtraStructReferencedObjects(FReferenceCollector& Collector)
{
	if (bComputeGraphInstanceInitialized)
	{
		Collector.AddPropertyReferences(FComputeGraphInstance::StaticStruct(), &ComputeGraphInstance);
	}

	for (TObjectPtr<UComputeDataProvider> Provider : ProvidersWithBufferExports)
	{
		Collector.AddReferencedObject(Provider);
	}
}

#if WITH_EDITOR
bool FPCGComputeGraphElement::operator==(const FPCGComputeGraphElement& Other) const
{
	return ComputeGraphIndex == Other.ComputeGraphIndex;
}
#endif

bool FPCGComputeGraphElement::ExecuteInternal(FPCGContext* InContext) const
{
	TRACE_CPUPROFILER_EVENT_SCOPE(FPCGComputeGraphElement::ExecuteInternal);
	check(InContext);
	check(InContext->SourceComponent.IsValid());
	check(IsInGameThread());

	FPCGComputeGraphContext* Context = static_cast<FPCGComputeGraphContext*>(InContext);

	if (!Context->ComputeGraph)
	{
		const UPCGComponent* Component = InContext->SourceComponent.Get();
		const UPCGGraph* TopGraph = Component ? Component->GetGraph() : nullptr;
		if (!ensure(TopGraph))
		{
			return true;
		}

		uint32 GenerationGridSize = PCGHiGenGrid::UninitializedGridSize();

		// Higen is always disabled within dynamic subgraphs - will retrieve Uninitialized tasks (which are always cooked).
		const UPCGGraph* DynamicSubgraph = InContext->Stack ? InContext->Stack->GetNearestDynamicSubgraphForCurrentFrame() : nullptr;

		if (TopGraph->IsHierarchicalGenerationEnabled() && !DynamicSubgraph)
		{
			if (Component->IsLocalComponent() || Component->IsPartitioned())
			{
				GenerationGridSize = Component->GetGenerationGridSize();
			}
		}

		if (UPCGSubsystem* Subsystem = Context->SourceComponent->GetSubsystem())
		{
			Context->ComputeGraph.Reset(Subsystem->GetComputeGraph(DynamicSubgraph ? DynamicSubgraph : TopGraph, GenerationGridSize, ComputeGraphIndex));
		}

		if (!ensure(Context->ComputeGraph))
		{
			return true;
		}

		Context->ComputeGraphIndex = ComputeGraphIndex;
	}

	// Drive the execution of a compute graph. The stages are commented below and numbered by the sequence in which they are executed.
	// The sequence appears out of order as calls so that paths that are executed multiple times (like checking for completion) are as
	// short as possible.

	auto SleepUntilNextFrame = [](FPCGComputeGraphContext* InContext)
	{
		check(InContext);
		InContext->bIsPaused = true;
		InContext->SourceComponent->GetSubsystem()->RegisterBeginTickAction([ContextHandle = InContext->GetOrCreateHandle()]()
		{
			if (TSharedPtr<FPCGContextHandle> SharedHandle = ContextHandle.Pin())
			{
				if (FPCGContext* ContextPtr = SharedHandle->GetContext())
				{
					ContextPtr->bIsPaused = false;
				}
			}
		});
	};

	// 7. Execution is complete when graph was enqueued/dispatched and all exports and readbacks are complete.
	if (Context->bGraphEnqueued && Context->ProvidersWithBufferExports.IsEmpty() && Context->ProvidersWithReadbacks.IsEmpty())
	{
		// Apply any read back element counts to the final data description.
		Context->DataBinding->ApplyElementCounts_GameThread();

#if WITH_EDITOR
		// Call both to start all required readbacks.
		const bool bDebugDrawDone = ExecuteDebugDraw(Context);
		const bool bInspectionDone = StoreDataForInspection(Context);

		if (!bDebugDrawDone || !bInspectionDone)
		{
			SleepUntilNextFrame(Context);
			return false;
		}
#endif

		Context->bExecutionSuccess = true;

		// Currently we don't output anything if processing any readback data processing failed.
		if (ensure(Context->bExecutionSuccess) && ensure(Context->DataBinding))
		{
			Context->OutputData = Context->DataBinding->OutputDataCollection;
		}

		return true;
	}

	// 3. If still compiling, try again next frame.
	if (Context->ComputeGraph->HasKernelResourcesPendingShaderCompilation())
	{
		UE_LOG(LogPCG, Verbose, TEXT("Deferring until next frame as the kernel has pending shader compilations."));
		SleepUntilNextFrame(Context);
		return false;
	}

	// 6. Keep waiting for execution to complete.
	if (Context->bGraphEnqueued)
	{
		if (Context->bGraphSubmitFailed)
		{
			// Submit failed, no choice but to exit so that execution doesn't hang.
			return true;
		}

		// Likely we need a frame to pass in order to make progress.
		SleepUntilNextFrame(Context);
		return false;
	}

	// 4. Initialize and parse incoming data for data sizes, attributes, etc that will drive buffer allocations and dispatch thread counts.
	if (!Context->DataBinding)
	{
		UPCGDataBinding* DataBinding = FPCGContext::NewObject_AnyThread<UPCGDataBinding>(Context);
		Context->DataBinding.Reset(DataBinding);

		Context->DataBinding->Initialize(Context->ComputeGraph.Get(), Context);

		// Perform validation after input data is initialized.
		if (!Context->ComputeGraph->IsGraphValid(InContext, /*bQuiet=*/false))
		{
			return true;
		}

		const bool bAnyComponentsSetup = SetupProceduralISMComponents(Context, DataBinding);

		if (bAnyComponentsSetup)
		{
			Context->SourceComponent->NotifyProceduralInstancesInUse();
		}

		const UPCGGraph* Graph = Context->Stack ? Context->Stack->GetNearestNonInlinedGraphForCurrentFrame() : nullptr;
		const UPCGGraph::FComputeGraphInstanceKey Key = { Context->SourceComponent->GetGenerationGridSize(), ComputeGraphIndex };

		if (Graph && Graph->RetrieveComputeGraphInstanceFromPool(Key, Context->ComputeGraphInstance))
		{
			Context->ComputeGraphInstance.InitializeDataProviders(Context->ComputeGraph.Get(), 0, Context->DataBinding.Get());
		}
		else
		{
			Context->ComputeGraphInstance.CreateDataProviders(Context->ComputeGraph.Get(), 0, Context->DataBinding.Get());
		}

		Context->bComputeGraphInstanceInitialized = true;

		// Register all providers running async operations.
		for (UComputeDataProvider* ComputeDataProvider : Context->ComputeGraphInstance.GetDataProviders())
		{
			UPCGDataCollectionDataProvider* DataProvider = Cast<UPCGDataCollectionDataProvider>(ComputeDataProvider);
			if (!DataProvider)
			{
				continue;
			}

			const bool bDataProviderDebugged = DataProvider->ProducerSettings && DataProvider->ProducerSettings->bDebug;

			if (DataProvider->IsExportRequired() || bDataProviderDebugged)
			{
				Context->ProvidersWithBufferExports.Add(DataProvider);

				TWeakObjectPtr<UPCGDataCollectionDataProvider> DataProviderWeak = DataProvider;

				const uint64 OriginatingGenerationCount = DataProvider->GenerationCounter;

				DataProvider->OnDataExported_GameThread().AddLambda([ContextHandle=Context->GetOrCreateHandle(), DataProviderWeak, GenerationCount=OriginatingGenerationCount]()
				{
					check(IsInGameThread());

					TSharedPtr<FPCGContextHandle> SharedHandle = ContextHandle.Pin();
					FPCGComputeGraphContext* ContextPtr = static_cast<FPCGComputeGraphContext*>(SharedHandle ? SharedHandle->GetContext() : nullptr);
					UPCGDataCollectionDataProvider* DataProvider = DataProviderWeak.Get();

					if (!DataProvider || !ContextPtr || GenerationCount != DataProvider->GenerationCounter)
					{
						// Safe to just jump out. The GPU buffer is ref counted.
						return;
					}

					ContextPtr->ProvidersWithBufferExports.Remove(DataProvider);

					if (ContextPtr->ProvidersWithBufferExports.IsEmpty())
					{
						ContextPtr->bIsPaused = false;
					}
				});
			}

			if (DataProvider->bExposeElementCounters)
			{
				Context->ProvidersWithReadbacks.Add(DataProvider);

				TWeakObjectPtr<UPCGDataCollectionDataProvider> DataProviderWeak = DataProvider;

				DataProvider->OnCountersReadBack_GameThread().AddLambda([ContextHandle=Context->GetOrCreateHandle(), DataProviderWeak]()
				{
					check(IsInGameThread());

					TSharedPtr<FPCGContextHandle> SharedHandle = ContextHandle.Pin();
					FPCGComputeGraphContext* ContextPtr = static_cast<FPCGComputeGraphContext*>(SharedHandle ? SharedHandle->GetContext() : nullptr);
					UPCGDataCollectionDataProvider* DataProvider = DataProviderWeak.Get();
					if (!DataProvider || !ContextPtr)
					{
						return;
					}

					ensure(ContextPtr->ProvidersWithReadbacks.Contains(DataProvider));
					ContextPtr->ProvidersWithReadbacks.Remove(DataProvider);

					if (ContextPtr->ProvidersWithReadbacks.IsEmpty())
					{
						ContextPtr->bIsPaused = false;
					}
				});
			}
		}

		if (bAnyComponentsSetup)
		{
			// Delay to give time for proxy to settle and for scene update to allocate space in the GPU scene.
			SleepUntilNextFrame(Context);
			return false;
		}
	}

	check(Context->DataBinding && InContext->SourceComponent.Get());

	if (!Context->bPrimitiveProxiesValidated)
	{
		bool bAllProxiesCreated = true;

		for (const TPair<TObjectPtr<const UPCGStaticMeshSpawnerKernel>, FPCGSpawnerPrimitives>& SpawnerToPrimitives : Context->DataBinding->MeshSpawnersToPrimitives)
		{
			for (const TObjectPtr<UPrimitiveComponent>& Primitive : SpawnerToPrimitives.Value.Primitives)
			{
				const UPCGProceduralISMComponent* PISMC = Cast<UPCGProceduralISMComponent>(Primitive);
				if (PISMC && PISMC->GetNumInstances() > 0 && !PISMC->GetSceneProxy())
				{
					bAllProxiesCreated = false;
					break;
				}
			}

			if (!bAllProxiesCreated)
			{
				break;
			}
		}

		if (!bAllProxiesCreated)
		{
			SleepUntilNextFrame(Context);
			return false;
		}

		Context->bPrimitiveProxiesValidated = true;
	}

	// Allow data providers to do early readbacks, which some may use to download analysis results which feed into final data descriptions.
	if (!Context->bDataProvidersReadbacksComplete)
	{
		bool bAllReady = true;

		for (UComputeDataProvider* ComputeDataProvider : Context->ComputeGraphInstance.GetDataProviders())
		{
			if (UPCGComputeDataProvider* DataProvider = Cast<UPCGComputeDataProvider>(ComputeDataProvider))
			{
				if (!DataProvider->PerformPreExecuteReadbacks_GameThread(Context->DataBinding.Get()))
				{
					bAllReady = false;
				}
			}
		}

		if (!bAllReady)
		{
			SleepUntilNextFrame(Context);
			return false;
		}

		Context->bDataProvidersReadbacksComplete = true;
	}

	// Prepare data providers for execution.
	if (!Context->bDataProvidersReady)
	{
		bool bAllReady = true;

		for (UComputeDataProvider* ComputeDataProvider : Context->ComputeGraphInstance.GetDataProviders())
		{
			if (UPCGComputeDataProvider* DataProvider = Cast<UPCGComputeDataProvider>(ComputeDataProvider))
			{
				if (!DataProvider->PrepareForExecute_GameThread(Context->DataBinding.Get()))
				{
					bAllReady = false;
				}
			}
		}

		if (!bAllReady)
		{
			SleepUntilNextFrame(Context);
			return false;
		}

		Context->bDataProvidersReady = true;
	}

	// 1. Prepare render resources. In editor, this will trigger shader compile if not compiled already.
	if (!Context->ComputeGraph->GetRenderProxy())
	{
		TRACE_CPUPROFILER_EVENT_SCOPE(Context->ComputeGraph->UpdateResources);

		Context->ComputeGraph->UpdateResources();

		SleepUntilNextFrame(Context);
		return false;
	}

	// 2. Validate compilation
	{
		// Add any messages that may have occurred during compilation to visual logs.
#if WITH_EDITOR
		LogCompilationMessages(Context);
#endif

		// If there was any error then we should abort.
		using FNodeAndCompileMessages = const TPair<TObjectKey<const UPCGNode>, TArray<FComputeKernelCompileMessage>>;
		for (FNodeAndCompileMessages& NodeAndCompileMessages : Context->ComputeGraph->KernelToCompileMessages)
		{
			for (const FComputeKernelCompileMessage& Message : NodeAndCompileMessages.Get<1>())
			{
				// Some error messages were getting lost, and we were only getting the final 'failed' message. Treat this as failure and report for now.
				// TODO: Revert the 'failed' part once we're happy all relevant issues are bubbling up.
				if (Message.Type == FComputeKernelCompileMessage::EMessageType::Error || Message.Text.Contains(TEXT("failed"), ESearchCase::IgnoreCase))
				{
					return true;
				}
			}
		}
	}

	// 5. Enqueue work to be executed when the GPU processes the current frame.
	{
		TRACE_CPUPROFILER_EVENT_SCOPE(ComputeGraphInstance.EnqueueWork);

		Context->bGraphEnqueued = Context->ComputeGraphInstance.EnqueueWork(
			Context->ComputeGraph.Get(),
			InContext->SourceComponent->GetScene(),
			ComputeTaskExecutionGroup::EndOfFrameUpdate,
			InContext->SourceComponent->GetOwner()->GetFName(),
			/*InFallbackDelegate=*/FSimpleDelegate::CreateLambda([ContextHandle = Context->GetOrCreateHandle()]()
			{
				// This render thread delegate will be executed if SubmitWork fails at any stage.
				FPCGContext::FSharedContext<FPCGComputeGraphContext> SharedContext(ContextHandle);
				FPCGComputeGraphContext* Context = SharedContext.Get();
				if (!Context)
				{
					return;
				}

				// Wake up so that we can terminate execution of the ComputeGraphElement.
				Context->bIsPaused = false;
				Context->bGraphSubmitFailed = true;
			}));
	}

	if (Context->bGraphEnqueued)
	{
		if (!Context->ProvidersWithBufferExports.IsEmpty())
		{
			// If we're running async operations (like preparing exports), go to sleep and let them wake us up later.
			Context->bIsPaused = true;
			return false;
		}
		else
		{
			// No operations to wait for, so signal completion.
			Context->bExecutionSuccess = true;
			return true;
		}
	}
	else
	{
		PCGE_LOG(Error, GraphAndLog, LOCTEXT("EnqueueFailed", "Compute graph enqueue failed, check log for errors."));
		ResetAsyncOperations(InContext);
		return true;
	}
}

bool FPCGComputeGraphElement::SetupProceduralISMComponents(FPCGContext* InContext, UPCGDataBinding* InBinding) const
{
	TRACE_CPUPROFILER_EVENT_SCOPE(FPCGComputeGraphElement::SetupProceduralISMComponents);
	check(InContext);
	check(InBinding);

	FPCGComputeGraphContext* Context = static_cast<FPCGComputeGraphContext*>(InContext);

	bool bAnyComponentsSetup = false;

	for (const UPCGStaticMeshSpawnerKernel* Kernel : Context->ComputeGraph->StaticMeshSpawners)
	{
		if (!ensure(Kernel))
		{
			continue;
		}

		bAnyComponentsSetup |= Kernel->SetupProceduralISMComponents(InContext, InBinding);
	}

	return bAnyComponentsSetup;
}

void FPCGComputeGraphElement::PostExecuteInternal(FPCGContext* InContext) const
{
	check(InContext);
	FPCGComputeGraphContext* Context = static_cast<FPCGComputeGraphContext*>(InContext);

	if (!Context->DataBinding)
	{
		return;
	}

#if WITH_EDITOR
	if (Context->bExecutionSuccess)
	{
		for (TSoftObjectPtr<const UPCGNode> NodePtr : Context->DataBinding->Graph->KernelToNode)
		{
			const UPCGNode* Node = NodePtr.Get();
			UPCGComponent* Component = Context->SourceComponent.Get();
			if (Component && Context->Stack && Node)
			{
				Component->NotifyNodeExecuted(Node, Context->Stack, /*InTimer=*/nullptr, /*bUsedCache*/false);
			}
		}
	}
#endif
}

void FPCGComputeGraphElement::AbortInternal(FPCGContext* InContext) const
{
	ResetAsyncOperations(InContext);
}

void FPCGComputeGraphElement::ResetAsyncOperations(FPCGContext* InContext) const
{
	check(IsInGameThread());

	if (InContext)
	{
		static_cast<FPCGComputeGraphContext*>(InContext)->ProvidersWithBufferExports.Reset();
	}
}

#if WITH_EDITOR
bool FPCGComputeGraphElement::ExecuteDebugDraw(FPCGComputeGraphContext* InContext) const
{
	if (!InContext || !InContext->DataBinding || InContext->DataBinding->DataToDebug.IsEmpty())
	{
		return true;
	}

	const FPCGDataVisualizationRegistry& DataVisRegistry = FPCGModule::GetConstPCGDataVisualizationRegistry();

	bool bAllDone = true;

	for (int Index = InContext->DataBinding->DataToDebug.Num() - 1; Index >= 0; --Index)
	{
		FPCGDataToDebug& DataToDebug = InContext->DataBinding->DataToDebug[Index];
		const UPCGProxyForGPUData* Proxy = DataToDebug.Proxy.Get();
		const UPCGSettings* ProducerSettings = DataToDebug.ProducerSettings.Get();

		if (Proxy && ProducerSettings)
		{
			UPCGProxyForGPUData::FReadbackResult Readback = Proxy->GetCPUData(InContext);
			if (Readback.bComplete)
			{
				if (Readback.TaggedData.Data)
				{
					if (const IPCGDataVisualization* DataVis = DataVisRegistry.GetDataVisualization(Readback.TaggedData.Data->GetClass()))
					{
						DataVis->ExecuteDebugDisplay(InContext, ProducerSettings, Readback.TaggedData.Data, InContext->GetTargetActor(nullptr));
					}
				}

				InContext->DataBinding->DataToDebug.RemoveAtSwap(Index);
			}
			else
			{
				// Readback needs another frame to complete.
				bAllDone = false;
			}
		}
		else
		{
			// Could not obtain proxy, remove this data.
			InContext->DataBinding->DataToDebug.RemoveAtSwap(Index);
		}
	}

	if (bAllDone)
	{
		InContext->DataBinding->DataToDebug.Empty();
	}

	return bAllDone;
}

bool FPCGComputeGraphElement::StoreDataForInspection(FPCGComputeGraphContext* InContext) const
{
	if (!InContext || !InContext->DataBinding || InContext->DataBinding->DataToInspect.IsEmpty() || !InContext->SourceComponent.IsValid())
	{
		return true;
	}

	const FPCGDataVisualizationRegistry& DataVisRegistry = FPCGModule::GetConstPCGDataVisualizationRegistry();

	bool bAllReady = true;

	// First ensure all are read back.
	for (FPCGDataToDebug& DataToInspect : InContext->DataBinding->DataToInspect)
	{
		const UPCGProxyForGPUData* Proxy = DataToInspect.Proxy.Get();
		const UPCGSettings* ProducerSettings = DataToInspect.ProducerSettings.Get();

		if (Proxy && ProducerSettings)
		{
			UPCGProxyForGPUData::FReadbackResult Readback = Proxy->GetCPUData(InContext);
			if (!Readback.bComplete)
			{
				bAllReady = false;
			}
		}
	}

	if (!bAllReady)
	{
		return false;
	}

	// Now collect all data into a collection and store it.
	TMap<const UPCGSettings*, FPCGDataCollection> SettingsToDataCollection;

	for (FPCGDataToDebug& DataToInspect : InContext->DataBinding->DataToInspect)
	{
		const UPCGProxyForGPUData* Proxy = DataToInspect.Proxy.Get();
		const UPCGSettings* ProducerSettings = DataToInspect.ProducerSettings.Get();

		if (Proxy && ProducerSettings)
		{
			UPCGProxyForGPUData::FReadbackResult Readback = Proxy->GetCPUData(InContext);
			if (ensure(Readback.bComplete && Readback.TaggedData.Data))
			{
				FPCGDataCollection& DataCollection = SettingsToDataCollection.FindOrAdd(ProducerSettings);
				FPCGTaggedData TaggedData = Readback.TaggedData;
				TaggedData.Pin = DataToInspect.PinLabel;
				DataCollection.TaggedData.Add(TaggedData);
			}
		}
	}

	for (TPair<const UPCGSettings*, FPCGDataCollection>& SettingsAndData : SettingsToDataCollection)
	{
		// Required by inspection code.
		SettingsAndData.Value.ComputeCrcs(/*bFullDataCrc=*/false);

		const UPCGNode* Node = Cast<UPCGNode>(SettingsAndData.Key->GetOuter());

		// TODO: Input data not yet supported.
		InContext->SourceComponent->StoreInspectionData(InContext->Stack, Node, /*InTimer=*/nullptr, /*InInputData=*/{}, SettingsAndData.Get<1>(), /*bUsedCache*/false);
	}

	InContext->DataBinding->DataToInspect.Empty();

	return bAllReady;
}

void FPCGComputeGraphElement::LogCompilationMessages(FPCGComputeGraphContext* InContext) const
{
	if (InContext->SourceComponent.IsValid() && InContext->Stack)
	{
		using FNodeAndCompileMessages = const TPair<TObjectKey<const UPCGNode>, TArray<FComputeKernelCompileMessage>>;
		for (FNodeAndCompileMessages& NodeAndCompileMessages : InContext->ComputeGraph->KernelToCompileMessages)
		{
			for (const FComputeKernelCompileMessage& Message : NodeAndCompileMessages.Get<1>())
			{
				// These messages already go to log. So just pick out the warnings and errors to display on graph. Need to convert
				// message type.
				ELogVerbosity::Type Verbosity = ELogVerbosity::All;
				if (Message.Type == FComputeKernelCompileMessage::EMessageType::Warning)
				{
					Verbosity = ELogVerbosity::Warning;
				}
				else if (Message.Type == FComputeKernelCompileMessage::EMessageType::Error)
				{
					Verbosity = ELogVerbosity::Error;
				}
				else if (Message.Text.Contains(TEXT("failed"), ESearchCase::IgnoreCase))
				{
					// Some error messages were getting lost, and we were only getting the final 'failed' message.
					// Treat this as failure and report for now.
					// TODO: Revert this once we're happy all relevant issues are bubbling up.
					Verbosity = ELogVerbosity::Error;
				}

				if (Verbosity < ELogVerbosity::Log)
				{
					if (UPCGSubsystem* Subsystem = UPCGSubsystem::GetInstance(InContext->SourceComponent->GetWorld()))
					{
						FPCGStack StackWithNode = *InContext->Stack;
						StackWithNode.PushFrame(NodeAndCompileMessages.Get<0>().ResolveObjectPtr());

						FText LogText;

						if (Message.Line != INDEX_NONE)
						{
							if (Message.ColumnStart != INDEX_NONE)
							{
								LogText = FText::Format(LOCTEXT("ErrorWithLineColFormat", "[{0},{1}] {2}"), Message.Line, Message.ColumnStart, FText::FromString(Message.Text));
							}
							else
							{
								LogText = FText::Format(LOCTEXT("ErrorWithLineFormat", "[{0}] {1}"), Message.Line, FText::FromString(Message.Text));
							}
						}
						else
						{
							LogText = FText::FromString(Message.Text);
						}

						Subsystem->GetNodeVisualLogsMutable().Log(StackWithNode, Verbosity, LogText);
					}
				}
			}
		}
	}
}
#endif

UPCGComputeGraphSettings::UPCGComputeGraphSettings()
{
#if WITH_EDITOR
	bExposeToLibrary = false;
#endif
}

FPCGElementPtr UPCGComputeGraphSettings::CreateElement() const
{
	return MakeShared<FPCGComputeGraphElement>(ComputeGraphIndex);
}

#undef LOCTEXT_NAMESPACE
