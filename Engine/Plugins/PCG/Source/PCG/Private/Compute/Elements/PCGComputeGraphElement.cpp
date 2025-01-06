// Copyright Epic Games, Inc. All Rights Reserved.

#include "Compute/Elements/PCGComputeGraphElement.h"

#include "PCGComponent.h"
#include "PCGGraph.h"
#include "PCGManagedResource.h"
#include "PCGModule.h"
#include "PCGSubsystem.h"
#include "Components/PCGProceduralISMComponent.h"
#include "Compute/PCGComputeCommon.h"
#include "Compute/Data/PCGProxyForGPUData.h"
#include "Compute/DataInterfaces/PCGDataCollectionDataInterface.h"
#include "Elements/PCGStaticMeshSpawner.h"
#include "Engine/StaticMesh.h"
#include "Graph/PCGGraphCompiler.h"
#include "InstanceDataPackers/PCGInstanceDataPackerBase.h"
#include "MeshSelectors/PCGMeshSelectorByAttribute.h"
#include "MeshSelectors/PCGMeshSelectorWeighted.h"

#include "ComputeWorkerInterface.h"
#include "ComputeFramework/ComputeFramework.h"
#include "ComputeFramework/ComputeKernelCompileResult.h"
#include "GameFramework/Actor.h"
#include "Logging/LogVerbosity.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(PCGComputeGraphElement)

#define LOCTEXT_NAMESPACE "PCGComputeGraphElement"

namespace PCGComputeGraphElement
{
	static const FText CouldNotLoadStaticMeshFormat = LOCTEXT("CouldNotLoadStaticMesh", "Could not load static mesh from path '{0}'.");
	static const FText TooManyPrimitivesFormat = LOCTEXT("TooManyPrimitives", "Attempted to emit too many primitive components, terminated after creating '{0}'.");
}

void FPCGComputeGraphContext::AddExtraStructReferencedObjects(FReferenceCollector& Collector)
{
	Collector.AddPropertyReferences(FComputeGraphInstance::StaticStruct(), &ComputeGraphInstance);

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
		UE_LOG(LogPCG, Log, TEXT("Deferring until next frame as the kernel has pending shader compilations."));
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

		Context->DataBinding->Initialize(Context->ComputeGraph.Get(), Context->SourceComponent, Context->InputData, Context->ComputeGraph->GetAttributeStaticTable());

		// Perform validation after input data is initialized.
		for (TSoftObjectPtr<const UPCGNode> Node : Context->ComputeGraph->KernelToNode)
		{
			const UPCGSettings* Settings = Node.Get() ? Node->GetSettings() : nullptr;

			if (!Settings || !Settings->IsKernelValid(Context, /*bQuiet=*/false))
			{
				return true;
			}
		}

		const bool bAnyComponentsSetup = SetupProceduralISMComponents(Context, DataBinding);

		if (bAnyComponentsSetup)
		{
			Context->SourceComponent->NotifyProceduralInstancesInUse();
		}

		{
			TRACE_CPUPROFILER_EVENT_SCOPE(ComputeGraphInstance.CreateDataProviders);
			Context->ComputeGraphInstance.CreateDataProviders(Context->ComputeGraph.Get(), 0, Context->DataBinding.Get());
		}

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

				DataProvider->OnDataExported_GameThread().AddLambda([ContextHandle=Context->GetOrCreateHandle(), DataProviderWeak]()
				{
					check(IsInGameThread());

					TSharedPtr<FPCGContextHandle> SharedHandle = ContextHandle.Pin();
					FPCGComputeGraphContext* ContextPtr = static_cast<FPCGComputeGraphContext*>(SharedHandle ? SharedHandle->GetContext() : nullptr);
					UPCGDataCollectionDataProvider* DataProvider = DataProviderWeak.Get();

					if (!DataProvider || !ContextPtr)
					{
						// Safe to just jump out. The GPU buffer is ref counted.
						return;
					}

					ensure(ContextPtr->ProvidersWithBufferExports.Contains(DataProvider));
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

		for (const TPair<TObjectPtr<const UPCGSettings>, FPCGSpawnerPrimitives>& SpawnerToPrimitives : Context->DataBinding->MeshSpawnersToPrimitives)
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
				FPCGComputeGraphContext* Context = FPCGContext::GetContextFromHandle<FPCGComputeGraphContext>(ContextHandle);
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

	for (TSoftObjectPtr<const UPCGSettings> Settings : Context->ComputeGraph->StaticMeshSpawners)
	{
		const UPCGStaticMeshSpawnerSettings* SpawnerSettings = Cast<UPCGStaticMeshSpawnerSettings>(Settings.Get());
		if (!ensure(SpawnerSettings) || !SpawnerSettings->bEnabled)
		{
			continue;
		}

		AActor* TargetActor = SpawnerSettings->TargetActor.Get() ? SpawnerSettings->TargetActor.Get() : InContext->GetTargetActor(nullptr);
		if (!ensure(SpawnerSettings->MeshSelectorParameters) || !ensure(TargetActor))
		{
			continue;
		}

		const FPCGDataCollectionDesc InputDataDesc = PCGDataForGPUHelpers::ComputeInputPinDataDesc(SpawnerSettings, PCGPinConstants::DefaultInputLabel, InBinding);

		const uint32 TotalInputPointCount = InputDataDesc.ComputeDataElementCount(EPCGDataType::Point);
		if (TotalInputPointCount == 0)
		{
			continue;
		}

		const FBox LocalBounds = InContext->SourceComponent->GetGridBounds().ShiftBy(-InContext->SourceComponent->GetOwner()->GetActorLocation());

		uint32 CustomFloatCount = 0;

		TArray<FUint32Vector4> AttributeIdOffsetStrides;
		if (SpawnerSettings->InstanceDataPackerParameters && SpawnerSettings->InstanceDataPackerParameters->GetAttributeNames(/*OutNames=*/nullptr))
		{
			TArray<FName> AttributeNames;
			SpawnerSettings->InstanceDataPackerParameters->GetAttributeNames(&AttributeNames);

			for (FName AttributeName : AttributeNames)
			{
				if (AttributeName == NAME_None)
				{
					PCG_KERNEL_VALIDATION_ERR(Context, SpawnerSettings, /*bQuiet=*/false,
						FText::Format(LOCTEXT("InstanceDataAttributeInvalid", "Invalid instance data attribute specified '{0}'."), FText::FromName(AttributeName)));

					continue;
				}

				if (!InputDataDesc.ContainsAttributeOnAnyData(AttributeName))
				{
					PCG_KERNEL_VALIDATION_ERR(Context, SpawnerSettings, /*bQuiet=*/false,
						FText::Format(LOCTEXT("InstanceDataAttributeNotFound", "Instance data attribute '{0}' not found."), FText::FromName(AttributeName)));

					continue;
				}
			}

			PCGDataForGPUHelpers::ComputeCustomFloatPacking(InContext, SpawnerSettings, AttributeNames, InBinding, InputDataDesc, CustomFloatCount, AttributeIdOffsetStrides);
		}

		TArray<float> PrimitiveSelectionCDF;
		int32 SelectorAttributeId = INDEX_NONE;
		TArray<int32> PrimitiveStringKeys;
		TArray<FBox> PrimitiveMeshBounds;
		TArray<FPCGProceduralISMComponentDescriptor> ComponentsToCreate;

		if (const UPCGMeshSelectorByAttribute* SelectorByAttribute = Cast<UPCGMeshSelectorByAttribute>(SpawnerSettings->MeshSelectorParameters))
		{
			const FName SelectorName = SelectorByAttribute->AttributeName;

			// Compute how many instances we expect for each mesh.
			TMap<int32, uint32> StringKeyToInstanceCount;

			for (const FPCGDataDesc& Desc : InputDataDesc.DataDescs)
			{
				if (Desc.ElementCount <= 0)
				{
					continue;
				}

				for (const FPCGKernelAttributeDesc& AttributeDesc : Desc.AttributeDescs)
				{
					if (AttributeDesc.Name == SelectorName)
					{
						if (AttributeDesc.Type == EPCGKernelAttributeType::StringKey)
						{
							ensure(SelectorAttributeId == INDEX_NONE || SelectorAttributeId == AttributeDesc.Index);
							SelectorAttributeId = AttributeDesc.Index;

							for (int32 AttributeStringKeyValue : AttributeDesc.GetUniqueStringKeys())
							{
								if (AttributeStringKeyValue > 0)
								{
									StringKeyToInstanceCount.FindOrAdd(AttributeStringKeyValue, 0) += Desc.ElementCount;
								}
							}

							// We could early out but we currently continue looping to generate the below warning for mismatched types.
						}
						else
						{
							// Currently only a single type per attribute name is supported (the name/type in the attribute table). It's possible to wire a graph
							// for which an attribute is present with multiple types. Warn if this is encountered.
							PCG_KERNEL_VALIDATION_WARN(Context, SpawnerSettings, /*bQuiet=*/false, FText::Format(
								LOCTEXT("MeshSelectorAttributeNotUsable", "Attribute '{0}' not usable for mesh selection, only attributes of type String Key are supported."),
								FText::FromName(SelectorName)));
						}
					}
				}
			}

			if (SelectorAttributeId == INDEX_NONE)
			{
				PCG_KERNEL_VALIDATION_ERR(Context, SpawnerSettings, /*bQuiet=*/false, FText::Format(
					LOCTEXT("MeshSelectorAttributeNotFound", "Mesh selector attribute '{0}' not found."),
					FText::FromName(SelectorName)));

				continue;
			}

			for (const TPair<int32, uint32>& StringKeyAndInstanceCount : StringKeyToInstanceCount)
			{
				if (!ensure(InBinding->GetStringTable().IsValidIndex(StringKeyAndInstanceCount.Key)))
				{
					continue;
				}

				const FString& MeshPathString = InBinding->GetStringTable()[StringKeyAndInstanceCount.Key];
				if (MeshPathString.IsEmpty())
				{
					continue;
				}

				if (ComponentsToCreate.Num() >= PCGComputeConstants::MAX_PRIMITIVE_COMPONENTS_PER_SPAWNER)
				{
					PCG_KERNEL_VALIDATION_WARN(Context, SpawnerSettings, /*bQuiet=*/false,
						FText::Format(PCGComputeGraphElement::TooManyPrimitivesFormat, FText::FromString(FString::FromInt(PCGComputeConstants::MAX_PRIMITIVE_COMPONENTS_PER_SPAWNER))));

					break;
				}

				UStaticMesh* StaticMesh = Cast<UStaticMesh>(FSoftObjectPath(MeshPathString).TryLoad());
				if (!StaticMesh)
				{
					PCG_KERNEL_VALIDATION_ERR(Context, SpawnerSettings, /*bQuiet=*/false,
						FText::Format(PCGComputeGraphElement::CouldNotLoadStaticMeshFormat, FText::FromString(MeshPathString)));

					continue;
				}

				FPCGProceduralISMComponentDescriptor Descriptor;
				Descriptor = SelectorByAttribute->TemplateDescriptor;
				Descriptor.NumInstances = StringKeyAndInstanceCount.Value;
				Descriptor.LocalBounds = LocalBounds;
				Descriptor.NumCustomFloats = CustomFloatCount;
				Descriptor.StaticMesh = StaticMesh;

				PrimitiveStringKeys.Add(StringKeyAndInstanceCount.Key);
				ComponentsToCreate.Add(MoveTemp(Descriptor));

				if (SpawnerSettings->bApplyMeshBoundsToPoints)
				{
					PrimitiveMeshBounds.Add(Descriptor.StaticMesh->GetBoundingBox());
				}
			}

			PrimitiveSelectionCDF.SetNumZeroed(ComponentsToCreate.Num());
		}
		else if (const UPCGMeshSelectorWeighted* SelectorWeighted = Cast<UPCGMeshSelectorWeighted>(SpawnerSettings->MeshSelectorParameters))
		{
			if (SelectorWeighted->MeshEntries.IsEmpty())
			{
				PCG_KERNEL_VALIDATION_ERR(Context, SpawnerSettings, /*bQuiet=*/false, LOCTEXT("NoMeshEntries", "No mesh entries provided."));

				continue;
			}

			float CumulativeWeight = 0.0f;

			float TotalWeight = 0.0f;
			for (const FPCGMeshSelectorWeightedEntry& Entry : SelectorWeighted->MeshEntries)
			{
				TotalWeight += Entry.Weight;
			}

			if (!ensure(TotalWeight > UE_SMALL_NUMBER))
			{
				continue;
			}

			PrimitiveSelectionCDF.Reserve(SelectorWeighted->MeshEntries.Num());

			for (const FPCGMeshSelectorWeightedEntry& Entry : SelectorWeighted->MeshEntries)
			{
				if (Entry.Descriptor.StaticMesh.IsNull())
				{
					continue;
				}

				if (ComponentsToCreate.Num() >= PCGComputeConstants::MAX_PRIMITIVE_COMPONENTS_PER_SPAWNER)
				{
					PCG_KERNEL_VALIDATION_WARN(Context, SpawnerSettings, /*bQuiet=*/false,
						FText::Format(PCGComputeGraphElement::TooManyPrimitivesFormat, FText::FromString(FString::FromInt(PCGComputeConstants::MAX_PRIMITIVE_COMPONENTS_PER_SPAWNER))));

					break;
				}

				if (UStaticMesh* StaticMesh = Entry.Descriptor.StaticMesh.LoadSynchronous())
				{
					const float Weight = float(Entry.Weight) / TotalWeight;
					CumulativeWeight += Weight;
					PrimitiveSelectionCDF.Add(CumulativeWeight);
					PrimitiveStringKeys.Add(InBinding->GetStringTable().IndexOfByKey(Entry.Descriptor.StaticMesh.ToString()));

					FPCGProceduralISMComponentDescriptor Descriptor;
					Descriptor = Entry.Descriptor;
					Descriptor.LocalBounds = LocalBounds;
					Descriptor.NumCustomFloats = CustomFloatCount;
					Descriptor.StaticMesh = StaticMesh;

					uint32 InstanceCount = FMath::CeilToInt(TotalInputPointCount * Weight);

					if (SelectorWeighted->MeshEntries.Num() > 1)
					{
						// Since we'll be selecting meshes based on random draws using the point random seeds which we don't have on CPU,
						// we may pick more or less than the expected number of instances for each mesh. Use binomial variance to calculate
						// the overallocation that gives 99.7% confidence (3 sigma).
						const double Variance = double(TotalInputPointCount) * Weight * (1.0f - Weight);
						const double Sigma = FMath::Sqrt(Variance);
						const uint32 AdditionalAllocation = FMath::CeilToInt(3.0f * Sigma);

						// Useful for debugging instance counts.
						//UE_LOG(LogPCG, Warning, TEXT("Over allocation, N = %d, P = %.2f, NP = %d, 3sig = %f, Extra = %d (%.2f%%), Calculated = %d, Final = %d"), TotalInputPointCount, Weight, InstanceCount, float(3.0f * Sigma), AdditionalAllocation, float(AdditionalAllocation) / TotalInputPointCount, InstanceCount + AdditionalAllocation, FMath::Min(InstanceCount + AdditionalAllocation, TotalInputPointCount));

						InstanceCount += AdditionalAllocation;
					}

					Descriptor.NumInstances = FMath::Min(InstanceCount, TotalInputPointCount);

					ComponentsToCreate.Add(MoveTemp(Descriptor));

					if (SpawnerSettings->bApplyMeshBoundsToPoints)
					{
						PrimitiveMeshBounds.Add(Descriptor.StaticMesh->GetBoundingBox());
					}
				}
				else
				{
					PCG_KERNEL_VALIDATION_ERR(Context, SpawnerSettings, /*bQuiet=*/false,
						FText::Format(PCGComputeGraphElement::CouldNotLoadStaticMeshFormat, FText::FromString(Entry.Descriptor.StaticMesh.ToString())));
				}
			}
		}

		// Validate instance count is not too large.
		{
			uint64 TotalInstanceCount = 0;
			for (const FPCGProceduralISMComponentDescriptor& Desc : ComponentsToCreate)
			{
				TotalInstanceCount += Desc.NumInstances;
			}

			if (TotalInstanceCount >= MAX_INSTANCE_ID)
			{
				PCG_KERNEL_VALIDATION_ERR(Context, SpawnerSettings, /*bQuiet=*/false, FText::Format(
					LOCTEXT("TooManyInstances", "Tried to spawn too many instances ({0}), procedural ISM component creation skipped and instances will not be rendered."), 
					FText::FromString(FString::FromInt(TotalInstanceCount))));

				return false;
			}
		}

		FPCGSpawnerPrimitives& Primitives = InBinding->MeshSpawnersToPrimitives.FindOrAdd(SpawnerSettings);
		Primitives.NumCustomFloats = CustomFloatCount;
		Primitives.AttributeIdOffsetStrides = MoveTemp(AttributeIdOffsetStrides);
		Primitives.SelectorAttributeId = SelectorAttributeId;
		Primitives.SelectionCDF = MoveTemp(PrimitiveSelectionCDF);
		Primitives.PrimitiveStringKeys = MoveTemp(PrimitiveStringKeys);
		Primitives.PrimitiveMeshBounds = MoveTemp(PrimitiveMeshBounds);

		for (const FPCGProceduralISMComponentDescriptor& Desc : ComponentsToCreate)
		{
			FPCGProceduralISMCBuilderParameters Params;
			Params.Descriptor = Desc;
			Params.bAllowDescriptorChanges = false;

			UPCGManagedProceduralISMComponent* MISMC = PCGManagedProceduralISMComponent::GetOrCreateManagedProceduralISMC(TargetActor, InContext->SourceComponent.Get(), SpawnerSettings->UID, Params);

			check(MISMC);
			MISMC->SetCrc(InContext->DependenciesCrc);

			// Don't bother registering the resource change as we're transient anyway.
			//InContext->TouchedResources.Emplace(MISMC);

			Primitives.Primitives.Add(MISMC->GetComponent());

			Primitives.NumInstancesAllPrimitives += Desc.NumInstances;

			bAnyComponentsSetup = true;
		}

		// Useful for debugging instance counts.
		//UE_LOG(LogPCG, Log, TEXT("Input points %d, total instance count %d (+ %.2f%%)"), TotalInputPointCount, Primitives.NumInstancesAllPrimitives, (float(Primitives.NumInstancesAllPrimitives - TotalInputPointCount) / TotalInputPointCount) * 100.0f);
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
				if (Readback.Data)
				{
					if (const IPCGDataVisualization* DataVis = DataVisRegistry.GetDataVisualization(Readback.Data->GetClass()))
					{
						DataVis->ExecuteDebugDisplay(InContext, ProducerSettings, Readback.Data, InContext->GetTargetActor(nullptr));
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
			if (ensure(Readback.bComplete && Readback.Data))
			{
				FPCGDataCollection& DataCollection = SettingsToDataCollection.FindOrAdd(ProducerSettings);
				FPCGTaggedData Data;
				Data.Data = Readback.Data;
				Data.Pin = DataToInspect.PinLabel;
				DataCollection.TaggedData.Add(Data);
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
