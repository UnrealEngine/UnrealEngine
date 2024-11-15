// Copyright Epic Games, Inc. All Rights Reserved.

#include "Elements/PCGAnimBankMeshSpawner.h"

#include "PCGComponent.h"
#include "PCGCustomVersion.h"
#include "PCGManagedResource.h"
#include "Compute/PCGComputeCommon.h"
#include "Compute/PCGDataBinding.h"
#include "Compute/DataInterfaces/PCGInstanceDataInterface.h"
#include "Compute/DataInterfaces/Elements/PCGAnimBankMeshSpawnerDataInterface.h"
#include "Data/PCGPointData.h"
#include "Data/PCGSpatialData.h"
#include "Elements/PCGAnimBankMeshSpawnerContext.h"
#include "Graph/PCGGPUGraphCompilationContext.h"
#include "Helpers/PCGActorHelpers.h"
#include "Helpers/PCGHelpers.h"
#include "InstanceDataPackers/PCGAnimBankMeshInstanceDataPackerBase.h"
#include "MeshSelectors/PCGAnimBankMeshSelectorBase.h"
#include "MeshSelectors/PCGAnimBankMeshSelectorByAttribute.h"
#include "MeshSelectors/PCGAnimBankMeshSelectorWeighted.h"

#include "Components/AnimBankMeshComponent.h"
#include "Engine/SkinnedAsset.h"
#include "Materials/MaterialInterface.h"
#include "ShaderCompilerCore.h"
#include "UObject/Package.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(PCGAnimBankMeshSpawner)

#define LOCTEXT_NAMESPACE "PCGAnimBankMeshSpawnerElement"

UPCGAnimBankMeshSpawnerSettings::UPCGAnimBankMeshSpawnerSettings(const FObjectInitializer &ObjectInitializer)
{
	MeshSelectorType = UPCGAnimBankMeshSelectorWeighted::StaticClass();
	// Implementation note: this should not have been done here (it should have been null), as it causes issues with copy & paste
	// when the thing to paste does not have that class for its instance.
	// However, removing it makes it that any object actually using the instance created by default would be lost.
	if (!this->HasAnyFlags(RF_ClassDefaultObject))
	{
		MeshSelectorParameters = ObjectInitializer.CreateDefaultSubobject<UPCGAnimBankMeshSelectorWeighted>(this, TEXT("DefaultSelectorInstance"));
	}
}

TCHAR const* UPCGAnimBankMeshSpawnerSettings::TemplateFilePath = TEXT("/Plugin/PCG/Private/Elements/PCGAnimBankMeshSpawner.usf");

bool UPCGAnimBankMeshSpawnerSettings::IsKernelValid(FPCGContext* InContext, bool bQuiet) const
{
	TRACE_CPUPROFILER_EVENT_SCOPE(UPCGAnimBankMeshSpawnerSettings::IsKernelValid);

	if (!Super::IsKernelValid(InContext, bQuiet))
	{
		return false;
	}

	if (UPCGAnimBankMeshSelectorWeighted* SelectorWeighted = Cast<UPCGAnimBankMeshSelectorWeighted>(MeshSelectorParameters))
	{
		if (SelectorWeighted->MeshEntries.IsEmpty())
		{
			PCG_KERNEL_VALIDATION_ERR(InContext, this, bQuiet, LOCTEXT("NoMeshEntries", "No meshes specified in selector."));
			return false;
		}

		for (const FPCGAnimBankMeshSelectorWeightedEntry& Entry : SelectorWeighted->MeshEntries)
		{
			if (Entry.Descriptor.SkinnedAsset.IsNull())
			{
				PCG_KERNEL_VALIDATION_ERR(InContext, this, bQuiet, LOCTEXT("UnassignedMesh", "Unassigned mesh."));
				return false;
			}

			for (const FSoftAnimBankItem& BankItem : Entry.Descriptor.BankItems)
			{
				if (BankItem.BankAsset.IsNull())
				{
					PCG_KERNEL_VALIDATION_ERR(InContext, this, bQuiet, LOCTEXT("UnassignedAnimBank", "Unassigned anim bank."));
					return false;
				}
			}
		}
	}
	else if (UPCGAnimBankMeshSelectorByAttribute* SelectorByAttribute = Cast<UPCGAnimBankMeshSelectorByAttribute>(MeshSelectorParameters))
	{
		if (SelectorByAttribute->AttributeName == NAME_None)
		{
			PCG_KERNEL_VALIDATION_ERR(InContext, this, bQuiet, LOCTEXT("NoMeshAttribute", "Mesh selector attribute name is 'None'."));
			return false;
		}
	}
	else
	{
		PCG_KERNEL_VALIDATION_ERR(InContext, this, bQuiet, LOCTEXT("InvalidMeshSelector", "Currently GPU AnimBank Mesh Spawner nodes must use PCGAnimBankMeshSelectorWeighted or UPCGAnimBankMeshSelectorByAttribute as the mesh selector type."));
		return false;
	}

	// Currently instance packers must be able to specify a full list of attribute names upfront, to build the attribute table at compile time.
	// TODO: We should be able to augment a static attribute table with new attributes at execution time, which will allow other types like regex.
	if (InstanceDataPackerParameters && !InstanceDataPackerParameters->GetAttributeNames(/*OutNames=*/nullptr))
	{
		PCG_KERNEL_VALIDATION_ERR(InContext, this, bQuiet, LOCTEXT("InvalidInstancePacker", "Selected instance packer does not support GPU execution."));
		return false;
	}

	return true;
}

FString UPCGAnimBankMeshSpawnerSettings::GetCookedKernelSource(const FPCGKernelAttributeTable& InAttributeStaticTable) const
{
	FString TemplateFile;
	ensure(LoadShaderSourceFile(TemplateFilePath, EShaderPlatform::SP_PCD3D_SM5, &TemplateFile, nullptr));
	return TemplateFile;
}

bool UPCGAnimBankMeshSpawnerSettings::ComputeOutputPinDataDesc(const UPCGPin* OutputPin, const UPCGDataBinding* Binding, FPCGDataCollectionDesc& OutDesc) const
{
	check(OutputPin);
	check(Binding);

	// Code assumes single output pin.
	if (!ensure(OutputPin->Properties.Label == PCGPinConstants::DefaultOutputLabel))
	{
		return false;
	}

	// First inspect data coming from CPU. Will return description if this node is a CPU node or in a different compute graph.
	if (Binding->ComputeCPUOutputPinDataDesc(OutputPin, OutDesc))
	{
		return true;
	}

	const FPCGDataCollectionDesc InputPinDesc = PCGDataForGPUHelpers::ComputeInputPinDataDesc(this, PCGPinConstants::DefaultInputLabel, Binding);
	
	// First forward input data to output.
	FPCGDataCollectionDesc OutputPinDesc = InputPinDesc;

	// Add output attribute (selected mesh).
	{
		// Create unique value keys for the output string.
		TArray<int32> UniqueStringKeys;
		if (UPCGAnimBankMeshSelectorWeighted* SelectorWeighted = Cast<UPCGAnimBankMeshSelectorWeighted>(MeshSelectorParameters))
		{
			// Weighted selection - add explicit strings from settings.
			for (const FPCGAnimBankMeshSelectorWeightedEntry& Entry : SelectorWeighted->MeshEntries)
			{
				const FString Value = Entry.Descriptor.SkinnedAsset.ToString();
				const int32 StringIndex = Binding->GetStringTable().IndexOfByKey(Value);
				if (ensureAlways(StringIndex != INDEX_NONE))
				{
					UniqueStringKeys.AddUnique(StringIndex);
				}
			}
		}
		else if (UPCGAnimBankMeshSelectorByAttribute* SelectorByAttribute = Cast<UPCGAnimBankMeshSelectorByAttribute>(MeshSelectorParameters))
		{
			// By-attribute selection - pass on strings from input attribute.
			if (SelectorByAttribute->AttributeName != NAME_None)
			{
				for (const FPCGDataDesc& InputDataDesc : InputPinDesc.DataDescs)
				{
					for (const FPCGKernelAttributeDesc& InputAttrDesc : InputDataDesc.AttributeDescs)
					{
						if (InputAttrDesc.Name == SelectorByAttribute->AttributeName)
						{
							for (int32 InputStringKey : InputAttrDesc.GetUniqueStringKeys())
							{
								UniqueStringKeys.AddUnique(InputStringKey);
							}
						}
					}
				}
			}
		}
		else if (MeshSelectorParameters)
		{
			UE_LOG(LogPCG, Warning, TEXT("Mesh selector not supported by GPU AnimBank Mesh Spawner: %s"), *MeshSelectorParameters->GetName());
		}

		OutputPinDesc.AddAttributeToAllData(FPCGKernelAttributeKey(OutAttributeName, EPCGKernelAttributeType::StringKey), Binding, &UniqueStringKeys);
	}

	OutDesc = OutputPinDesc;
	return true;
}

void UPCGAnimBankMeshSpawnerSettings::GetKernelAttributeKeys(TArray<FPCGKernelAttributeKey>& OutKeys) const
{
	// Register the attribute this node creates.
	OutKeys.AddUnique(FPCGKernelAttributeKey(OutAttributeName, EPCGKernelAttributeType::StringKey));
}

void UPCGAnimBankMeshSpawnerSettings::AddStaticCreatedStrings(TArray<FString>& InOutStringTable) const
{
	if (UPCGAnimBankMeshSelectorWeighted* SelectorWeighted = Cast<UPCGAnimBankMeshSelectorWeighted>(MeshSelectorParameters))
	{
		for (const FPCGAnimBankMeshSelectorWeightedEntry& Entry : SelectorWeighted->MeshEntries)
		{
			InOutStringTable.AddUnique(Entry.Descriptor.SkinnedAsset.ToString());
		}
	}
}

int UPCGAnimBankMeshSpawnerSettings::ComputeKernelThreadCount(const UPCGDataBinding* Binding) const
{
	const UPCGNode* Node = CastChecked<UPCGNode>(GetOuter());
	const UPCGPin* Pin = Node->GetInputPin(PCGPinConstants::DefaultInputLabel);

	return PCGDataForGPUHelpers::ComputeInputPinDataDesc(Pin, Binding).ComputeDataElementCount(EPCGDataType::Point);
}

#if WITH_EDITOR
void UPCGAnimBankMeshSpawnerSettings::CreateAdditionalInputDataInterfaces(FPCGGPUCompilationContext& InOutContext, UObject* InObjectOuter, TArray<TObjectPtr<UComputeDataInterface>>& OutDataInterfaces) const
{
	Super::CreateAdditionalInputDataInterfaces(InOutContext, InObjectOuter, OutDataInterfaces);

	TObjectPtr<UPCGAnimBankMeshSpawnerDataInterface> NodeDI = InOutContext.NewObject_AnyThread<UPCGAnimBankMeshSpawnerDataInterface>(InObjectOuter);
	NodeDI->Settings = this;
	OutDataInterfaces.Add(NodeDI);
}

void UPCGAnimBankMeshSpawnerSettings::CreateAdditionalOutputDataInterfaces(FPCGGPUCompilationContext& InOutContext, UObject* InObjectOuter, TArray<TObjectPtr<UComputeDataInterface>>& OutDataInterfaces) const
{
	Super::CreateAdditionalOutputDataInterfaces(InOutContext, InObjectOuter, OutDataInterfaces);

	UPCGInstanceDataInterface* InstanceDI = InOutContext.NewObject_AnyThread<UPCGInstanceDataInterface>(InObjectOuter);
	InstanceDI->SetProducerSettings(this);
	InstanceDI->InputPinProvidingData = PCGPinConstants::DefaultInputLabel;
	OutDataInterfaces.Add(InstanceDI);
}

FText UPCGAnimBankMeshSpawnerSettings::GetDefaultNodeTitle() const
{
	return LOCTEXT("NodeTitle", "AnimBank Mesh Spawner");
}

void UPCGAnimBankMeshSpawnerSettings::ApplyDeprecation(UPCGNode* InOutNode)
{
	check(InOutNode);
	Super::ApplyDeprecation(InOutNode);
}
#endif

TArray<FPCGPinProperties> UPCGAnimBankMeshSpawnerSettings::InputPinProperties() const
{
	// Note: If executing on the GPU, we need to prevent multiple connections on inputs, since it is not supported at this time.
	// Also note: Since the ShouldExecuteOnGPU() is already tied to structural changes, we don't need to implement any logic for this in GetChangeTypeForProperty()
	const bool bAllowMultipleConnections = !ShouldExecuteOnGPU();

	TArray<FPCGPinProperties> Properties;
	FPCGPinProperties& InputPinProperty = Properties.Emplace_GetRef(PCGPinConstants::DefaultInputLabel, EPCGDataType::Point, bAllowMultipleConnections);
	InputPinProperty.SetRequiredPin();

	return Properties;
}

FPCGElementPtr UPCGAnimBankMeshSpawnerSettings::CreateElement() const
{
	return MakeShared<FPCGAnimBankMeshSpawnerElement>();
}

FPCGContext* FPCGAnimBankMeshSpawnerElement::CreateContext()
{
	return new FPCGAnimBankMeshSpawnerContext();
}

bool FPCGAnimBankMeshSpawnerElement::PrepareDataInternal(FPCGContext* InContext) const
{
	TRACE_CPUPROFILER_EVENT_SCOPE(FPCGAnimBankMeshSpawnerElement::PrepareDataInternal);
	// TODO : time-sliced implementation
	FPCGAnimBankMeshSpawnerContext* Context = static_cast<FPCGAnimBankMeshSpawnerContext*>(InContext);
	const UPCGAnimBankMeshSpawnerSettings* Settings = Context->GetInputSettings<UPCGAnimBankMeshSpawnerSettings>();
	check(Settings);

	if (!Settings->MeshSelectorParameters)
	{
		PCGE_LOG(Error, GraphAndLog, LOCTEXT("InvalidMeshSelectorInstance", "Invalid MeshSelector instance, try reselecting the MeshSelector type"));
		return true;
	}

	if (!Context->SourceComponent.Get())
	{
		return true;
	}

#if WITH_EDITOR
	// In editor, we always want to generate this data for inspection & to prevent caching issues
	const bool bGenerateOutput = true;
#else
	const bool bGenerateOutput = Context->Node && Context->Node->IsOutputPinConnected(PCGPinConstants::DefaultOutputLabel);
#endif

	// Check if we can reuse existing resources
	bool& bSkippedDueToReuse = Context->bSkippedDueToReuse;

	if (!Context->bReuseCheckDone)
	{
		// Compute CRC if it has not been computed (it likely isn't, but this is to futureproof this)
		if (!Context->DependenciesCrc.IsValid())
		{
			GetDependenciesCrc(Context->InputData, Settings, Context->SourceComponent.Get(), Context->DependenciesCrc);
		}
		
		if (Context->DependenciesCrc.IsValid())
		{
			TArray<UPCGManagedAnimBankMeshComponent*> MABMCs;
			Context->SourceComponent->ForEachManagedResource([&MABMCs, &Context, Settings](UPCGManagedResource* InResource)
			{
				if (UPCGManagedAnimBankMeshComponent* Resource = Cast<UPCGManagedAnimBankMeshComponent>(InResource))
				{
					if (Resource->GetCrc().IsValid() && Resource->GetCrc() == Context->DependenciesCrc)
					{
						MABMCs.Add(Resource);
					}
				}
			});

			for (UPCGManagedAnimBankMeshComponent* MABMC : MABMCs)
			{
				if (!MABMC->IsMarkedUnused() && Settings->bWarnOnIdenticalSpawn)
				{
					// TODO: Revisit if the stack is added to the managed components at creation
					PCGLog::LogWarningOnGraph(LOCTEXT("IdenticalABMCSpawn", "Identical AnimBank Mesh Component spawn occurred. It may be beneficial to re-check graph logic for identical spawn conditions (same mesh descriptor at same location, etc) or repeated nodes."), Context);
				}

				MABMC->MarkAsReused();
			}

			if (!MABMCs.IsEmpty())
			{
				bSkippedDueToReuse = true;
			}
		}

		Context->bReuseCheckDone = true;
	}

	// Early out - if we've established we could reuse resources and there is no need to generate an output, quit now
	if (!bGenerateOutput && bSkippedDueToReuse)
	{
		return true;
	}

	// perform mesh selection
	TArray<FPCGTaggedData> Inputs = Context->InputData.GetInputs();
	TArray<FPCGTaggedData>& Outputs = Context->OutputData.TaggedData;

	while(Context->CurrentInputIndex < Inputs.Num())
	{
		if (!Context->bCurrentInputSetup)
		{
			const FPCGTaggedData& Input = Inputs[Context->CurrentInputIndex];
			const UPCGSpatialData* SpatialData = Cast<UPCGSpatialData>(Input.Data);

			if (!SpatialData)
			{
				PCGE_LOG(Error, GraphAndLog, LOCTEXT("InvalidInputData", "Invalid input data"));
				++Context->CurrentInputIndex;
				continue;
			}

			const UPCGPointData* PointData = SpatialData->ToPointData(Context);
			if (!PointData)
			{
				PCGE_LOG(Error, GraphAndLog, LOCTEXT("NoPointDataInInput", "Unable to get point data from input"));
				++Context->CurrentInputIndex;
				continue;
			}

			AActor* TargetActor = Settings->TargetActor.Get() ? Settings->TargetActor.Get() : Context->GetTargetActor(nullptr);
			if (!TargetActor)
			{
				PCGE_LOG(Error, GraphAndLog, LOCTEXT("InvalidTargetActor", "Invalid target actor. Ensure TargetActor member is initialized when creating SpatialData."));
				++Context->CurrentInputIndex;
				continue;
			}

			if (bGenerateOutput)
			{
				FPCGTaggedData& Output = Outputs.Add_GetRef(Input);

				UPCGPointData* OutputPointData = FPCGContext::NewObject_AnyThread<UPCGPointData>(Context);
				OutputPointData->InitializeFromData(PointData);

				if (OutputPointData->Metadata->HasAttribute(Settings->OutAttributeName))
				{
					OutputPointData->Metadata->DeleteAttribute(Settings->OutAttributeName);
					PCGE_LOG(Verbose, LogOnly, FText::Format(LOCTEXT("AttributeOverwritten", "Metadata attribute '{0}' is being overwritten in the output data"), FText::FromName(Settings->OutAttributeName)));
				}

				OutputPointData->Metadata->CreateStringAttribute(Settings->OutAttributeName, FName(NAME_None).ToString(), /*bAllowsInterpolation=*/false);

				Output.Data = OutputPointData;
				check(!Context->CurrentOutputPointData);
				Context->CurrentOutputPointData = OutputPointData;
			}

			FPCGAnimBankMeshSpawnerContext::FPackedInstanceListData& InstanceListData = Context->MeshInstancesData.Emplace_GetRef();
			InstanceListData.TargetActor = TargetActor;
			InstanceListData.SpatialData = PointData;

			Context->CurrentPointData = PointData;
			Context->bCurrentInputSetup = true;
		}

		// TODO: If we know we re-use the mesh components, we should not run the Selection, as it can be pretty costly.
		// At the moment, the selection is filling the output point data, so it is necessary to run it. But we should just hit the cache in that case.
		if (!Context->bSelectionDone)
		{
			check(Context->CurrentPointData);
			Context->bSelectionDone = Settings->MeshSelectorParameters->SelectInstances(*Context, Settings, Context->CurrentPointData, Context->MeshInstancesData.Last().MeshInstances, Context->CurrentOutputPointData);
		}

		if (!Context->bSelectionDone)
		{
			return false;
		}

		// If we need the output but would otherwise skip the resource creation, we don't need to run the instance packing part of the processing
		if (!bSkippedDueToReuse)
		{
			TArray<FPCGAnimBankMeshPackedCustomData>& PackedCustomData = Context->MeshInstancesData.Last().PackedCustomData;
			const TArray<FPCGAnimBankMeshInstanceList>& MeshInstances = Context->MeshInstancesData.Last().MeshInstances;

			if (PackedCustomData.Num() != MeshInstances.Num())
			{
				PackedCustomData.SetNum(MeshInstances.Num());
			}

			if (Settings->InstanceDataPackerParameters)
			{
				for (int32 InstanceListIndex = 0; InstanceListIndex < MeshInstances.Num(); ++InstanceListIndex)
				{
					Settings->InstanceDataPackerParameters->PackInstances(*Context, Context->CurrentPointData, MeshInstances[InstanceListIndex], PackedCustomData[InstanceListIndex]);
				}
			}
		}

		// We're done - cleanup for next iteration if we still have time
		++Context->CurrentInputIndex;
		Context->ResetInputIterationData();

		// Continue on to next iteration if there is time left, otherwise, exit here
		if (Context->AsyncState.ShouldStop() && Context->CurrentInputIndex < Inputs.Num())
		{
			return false;
		}
	}

	IPCGAsyncLoadingContext* AsyncLoadingContext = static_cast<IPCGAsyncLoadingContext*>(Context);

	if (Context->CurrentInputIndex == Inputs.Num() && !AsyncLoadingContext->WasLoadRequested() && !Context->MeshInstancesData.IsEmpty() && !Settings->bSynchronousLoad)
	{
		TArray<FSoftObjectPath> ObjectsToLoad;
		for (const FPCGAnimBankMeshSpawnerContext::FPackedInstanceListData& InstanceData : Context->MeshInstancesData)
		{
			for (const FPCGAnimBankMeshInstanceList& MeshInstanceList : InstanceData.MeshInstances)
			{
				if (!MeshInstanceList.Descriptor.SkinnedAsset.IsNull())
				{
					ObjectsToLoad.AddUnique(MeshInstanceList.Descriptor.SkinnedAsset.ToSoftObjectPath());
				}

			#if 0 // AB-TODO
				for (const TSoftObjectPtr<UMaterialInterface>& OverrideMaterial : MeshInstanceList.Descriptor.OverrideMaterials)
				{
					if (!OverrideMaterial.IsNull())
					{
						ObjectsToLoad.AddUnique(OverrideMaterial.ToSoftObjectPath());
					}
				}

			#endif
			}
		}

		return AsyncLoadingContext->RequestResourceLoad(Context, std::move(ObjectsToLoad), /*bAsynchronous=*/true);
	}

	return true;
}

bool FPCGAnimBankMeshSpawnerElement::ExecuteInternal(FPCGContext* InContext) const
{
	TRACE_CPUPROFILER_EVENT_SCOPE(FPCGAnimBankMeshSpawnerElement::Execute);
	FPCGAnimBankMeshSpawnerContext* Context = static_cast<FPCGAnimBankMeshSpawnerContext*>(InContext);
	const UPCGAnimBankMeshSpawnerSettings* Settings = Context->GetInputSettings<UPCGAnimBankMeshSpawnerSettings>();
	check(Settings && !Settings->ShouldExecuteOnGPU());

	while(!Context->MeshInstancesData.IsEmpty())
	{
		const FPCGAnimBankMeshSpawnerContext::FPackedInstanceListData& InstanceList = Context->MeshInstancesData.Last();
		check(Context->bSkippedDueToReuse || InstanceList.MeshInstances.Num() == InstanceList.PackedCustomData.Num());

		const bool bTargetActorValid = (InstanceList.TargetActor && IsValid(InstanceList.TargetActor));

		if (bTargetActorValid)
		{
			while (Context->CurrentDataIndex < InstanceList.MeshInstances.Num())
			{
				const FPCGAnimBankMeshInstanceList& MeshInstance = InstanceList.MeshInstances[Context->CurrentDataIndex];
				// We always have mesh instances, but if we are in re-use, we don't compute the packed custom data.
				const FPCGAnimBankMeshPackedCustomData* PackedCustomData = InstanceList.PackedCustomData.IsValidIndex(Context->CurrentDataIndex) ? &InstanceList.PackedCustomData[Context->CurrentDataIndex] : nullptr;
				SpawnAnimBankMeshInstances(Context, MeshInstance, InstanceList.TargetActor, PackedCustomData);

				// Now that the mesh is loaded/spawned, set the bounds to out points if requested.
				if (MeshInstance.Descriptor.SkinnedAsset && Settings->bApplyMeshBoundsToPoints)
				{
					if (TMap<UPCGPointData*, TArray<int32>>* OutPointDataToPointIndex = Context->MeshToOutPoints.Find(MeshInstance.Descriptor.SkinnedAsset))
					{
						const FBox Bounds = MeshInstance.Descriptor.SkinnedAsset->GetBounds().GetBox();
						for (TPair<UPCGPointData*, TArray<int32>>& It : *OutPointDataToPointIndex)
						{
							check(It.Key);
							TArray<FPCGPoint>& OutPoints = It.Key->GetMutablePoints();
							for (int32 Index : It.Value)
							{
								FPCGPoint& Point = OutPoints[Index];
								Point.BoundsMin = Bounds.Min;
								Point.BoundsMax = Bounds.Max;
							}
						}
					}
				}

				++Context->CurrentDataIndex;

				if (Context->AsyncState.ShouldStop())
				{
					break;
				}
			}
		}

		if (!bTargetActorValid || Context->CurrentDataIndex == InstanceList.MeshInstances.Num())
		{
			Context->MeshInstancesData.RemoveAtSwap(Context->MeshInstancesData.Num() - 1);
			Context->CurrentDataIndex = 0;
		}

		if (Context->AsyncState.ShouldStop())
		{
			break;
		}
	}

	const bool bFinishedExecution = Context->MeshInstancesData.IsEmpty();
	if (bFinishedExecution)
	{
		if (AActor* TargetActor = Settings->TargetActor.Get() ? Settings->TargetActor.Get() : Context->GetTargetActor(nullptr))
		{
			for (UFunction* Function : PCGHelpers::FindUserFunctions(TargetActor->GetClass(), Settings->PostProcessFunctionNames, { UPCGFunctionPrototypes::GetPrototypeWithNoParams() }, Context))
			{
				TargetActor->ProcessEvent(Function, nullptr);
			}
		}
	}

	return bFinishedExecution;
}

bool FPCGAnimBankMeshSpawnerElement::CanExecuteOnlyOnMainThread(FPCGContext* Context) const
{
	// PrepareData can call UPCGManagedComponent::MarkAsReused which registers the mesh component, which can go into Chaos code that asserts if not on main thread.
	// TODO: We can likely re-enable multi-threading for PrepareData if we move the call to MarkAsReused to Execute. There should hopefully not be
	// wider contention on resources resources are not shared across nodes and are also per-component.
	return !Context || Context->CurrentPhase == EPCGExecutionPhase::Execute || Context->CurrentPhase == EPCGExecutionPhase::PrepareData;
}

void FPCGAnimBankMeshSpawnerElement::SpawnAnimBankMeshInstances(FPCGAnimBankMeshSpawnerContext* Context, const FPCGAnimBankMeshInstanceList& InstanceList, AActor* TargetActor, const FPCGAnimBankMeshPackedCustomData* InPackedCustomData) const
{
	// Populate the mesh component from the previously prepared entries
	TRACE_CPUPROFILER_EVENT_SCOPE(FPCGAnimBankMeshSpawnerElement::Execute::PopulateAB);

	if (InstanceList.Instances.Num() == 0)
	{
		return;
	}

	// Will be synchronously loaded if not loaded. But by default it should already have been loaded asynchronously in PrepareData, so this is free.
	USkinnedAsset* LoadedMesh = InstanceList.Descriptor.SkinnedAsset.LoadSynchronous();

	if (!LoadedMesh)
	{
		// Either we have no mesh (so nothing to do) or the mesh couldn't be loaded
		if (InstanceList.Descriptor.SkinnedAsset.IsValid())
		{
			PCGE_LOG(Error, GraphAndLog, FText::Format(LOCTEXT("MeshLoadFailed", "Unable to load mesh '{0}'"), FText::FromString(InstanceList.Descriptor.SkinnedAsset.ToString())));
		}

		return;
	}

	// Don't spawn meshes if we reuse the ISMCs, but we still want to be sure that the mesh is loaded at least (for operations downstream).
	if (Context->bSkippedDueToReuse)
	{
		return;
	}

#if 0 // AB-TODO
	for (TSoftObjectPtr<UMaterialInterface> OverrideMaterial : InstanceList.Descriptor.OverrideMaterials)
	{
		// Will be synchronously loaded if not loaded. But by default it should already have been loaded asynchronously in PrepareData, so this is free.
		if (OverrideMaterial.IsValid() && !OverrideMaterial.LoadSynchronous())
		{
			PCGE_LOG(Error, GraphAndLog, FText::Format(LOCTEXT("OverrideMaterialLoadFailed", "Unable to load override material '{0}'"), FText::FromString(OverrideMaterial.ToString())));
			return;
		}
	}
#endif

	// If we spawn the meshes, we should have computed a packed custom data.
	if (!ensure(InPackedCustomData))
	{
		return;
	}

	const FPCGAnimBankMeshPackedCustomData& PackedCustomData = *InPackedCustomData;

	FPCGAnimBankMeshComponentBuilderParams Params;
	Params.Descriptor = InstanceList.Descriptor;
	Params.NumCustomDataFloats = PackedCustomData.NumCustomDataFloats;

	// If the root actor we're binding to is movable, then the component should be movable by default
	if (USceneComponent* SceneComponent = TargetActor->GetRootComponent())
	{
		Params.Descriptor.Mobility = SceneComponent->Mobility;
	}

	const UPCGAnimBankMeshSpawnerSettings* Settings = Context->GetInputSettings<UPCGAnimBankMeshSpawnerSettings>();
	check(Settings);

	Params.SettingsCrc = Settings->GetSettingsCrc();
	ensure(Params.SettingsCrc.IsValid());

	UPCGManagedAnimBankMeshComponent* MABMC = UPCGActorHelpers::GetOrCreateManagedABMC(TargetActor, Context->SourceComponent.Get(), Params, Context);

	check(MABMC);
	MABMC->SetCrc(Context->DependenciesCrc);

	// Keep track of all touched resources in the context, because if the execution is cancelled during the SMS execution
	// we cannot easily guarantee that the state (esp. vs CRCs) is going to be entirely valid
	Context->TouchedResources.Emplace(MABMC);

	UAnimBankMeshComponent* ABMC = MABMC->GetComponent();
	check(ABMC);

	const int32 PreExistingInstanceCount = ABMC->GetInstanceCount();
	const int32 NewInstanceCount = InstanceList.Instances.Num();
	const int32 NumCustomDataFloats = PackedCustomData.NumCustomDataFloats;

	check((ABMC->NumCustomDataFloats == 0 && PreExistingInstanceCount == 0) || ABMC->NumCustomDataFloats == NumCustomDataFloats);
	ABMC->SetNumCustomDataFloats(NumCustomDataFloats);

	// The index in ABMC PerInstanceSMCustomData where we should pick up to begin inserting new floats
	const int32 PreviousCustomDataOffset = PreExistingInstanceCount * NumCustomDataFloats;

	// Populate the instances
	ABMC->AddInstances(InstanceList.Instances, /*bShouldReturnIndices=*/false, /*bWorldSpace=*/true);

	// Copy new CustomData into the ABMC PerInstanceSMCustomData
	if (NumCustomDataFloats > 0)
	{
		check(PreviousCustomDataOffset + PackedCustomData.CustomData.Num() == ABMC->InstanceCustomData.Num());
		for (int32 NewIndex = 0; NewIndex < NewInstanceCount; ++NewIndex)
		{
			ABMC->SetCustomData(PreExistingInstanceCount + NewIndex, MakeArrayView(&PackedCustomData.CustomData[NewIndex * NumCustomDataFloats], NumCustomDataFloats));
		}
	}

	ABMC->UpdateBounds();

	{
		PCGE_LOG(Verbose, LogOnly, FText::Format(LOCTEXT("GenerationInfo", "Added {0} instances of '{1}' on actor '{2}'"),
			InstanceList.Instances.Num(), FText::FromString(InstanceList.Descriptor.SkinnedAsset->GetFName().ToString()), FText::FromString(TargetActor->GetFName().ToString())));
	}
}

void FPCGAnimBankMeshSpawnerElement::AbortInternal(FPCGContext* InContext) const
{
	TRACE_CPUPROFILER_EVENT_SCOPE(FPCGAnimBankMeshSpawnerElement::AbortInternal);
	// It is possible to Abort a ready task with no context yet
	if (!InContext)
	{
		return;
	}

	FPCGAnimBankMeshSpawnerContext* Context = static_cast<FPCGAnimBankMeshSpawnerContext*>(InContext);

	// Any resources we've touched during the execution of this node can potentially be in a "not-quite complete state" especially if we have multiple sources of data writing to the same ISMC.
	// In this case, we're aiming to mark the resources as "Unused" so they are picked up to be removed during the component's OnProcessGraphAborted, which is why we call Release here.
	for (TWeakObjectPtr<UPCGManagedAnimBankMeshComponent> ManagedResource : Context->TouchedResources)
	{
		if(ManagedResource.IsValid())
		{
			TSet<TSoftObjectPtr<AActor>> Dummy;
			ManagedResource->Release(/*bHardRelease=*/false, Dummy);
		}
	}
}

void UPCGAnimBankMeshSpawnerSettings::PostLoad()
{
	Super::PostLoad();

	const EObjectFlags Flags = GetMaskedFlags(RF_PropagateToSubObjects) | RF_Transactional;
	
	if (!MeshSelectorParameters)
	{
		RefreshMeshSelector();
	}
	else
	{
		MeshSelectorParameters->SetFlags(Flags);
	}

	if (!InstanceDataPackerParameters)
	{
		RefreshInstancePacker();
	}
	else
	{
		InstanceDataPackerParameters->SetFlags(Flags);
	}
}

#if WITH_EDITOR
void UPCGAnimBankMeshSpawnerSettings::PostEditChangeProperty(FPropertyChangedEvent& PropertyChangedEvent) 
{
	if (PropertyChangedEvent.Property)
	{
		const FName& PropertyName = PropertyChangedEvent.Property->GetFName();

		if (PropertyName == GET_MEMBER_NAME_CHECKED(UPCGAnimBankMeshSpawnerSettings, MeshSelectorType))
		{
			RefreshMeshSelector();
		} 
		else if (PropertyName == GET_MEMBER_NAME_CHECKED(UPCGAnimBankMeshSpawnerSettings, InstanceDataPackerType))
		{
			RefreshInstancePacker();
		}
	}

	Super::PostEditChangeProperty(PropertyChangedEvent);
}

bool UPCGAnimBankMeshSpawnerSettings::CanEditChange(const FProperty* InProperty) const
{
	// TODO: In place temporarily, until the other two modes are supported
	if (InProperty->GetFName() == GET_MEMBER_NAME_CHECKED(UPCGAnimBankMeshSpawnerSettings, AnimBankMeshComponentPropertyOverrides))
	{
		if (!MeshSelectorType->IsChildOf(UPCGAnimBankMeshSelectorByAttribute::StaticClass()))
		{
			return false;
		}
	}

	return Super::CanEditChange(InProperty);
}
#endif

void UPCGAnimBankMeshSpawnerSettings::SetMeshSelectorType(TSubclassOf<UPCGAnimBankMeshSelectorBase> InMeshSelectorType) 
{
	if (!MeshSelectorParameters || InMeshSelectorType != MeshSelectorType)
	{
		if (InMeshSelectorType != MeshSelectorType)
		{
			MeshSelectorType = InMeshSelectorType;
		}
		
		RefreshMeshSelector();
	}
}

void UPCGAnimBankMeshSpawnerSettings::SetInstancePackerType(TSubclassOf<UPCGAnimBankMeshInstanceDataPackerBase> InInstancePackerType) 
{
	if (!InstanceDataPackerParameters || InInstancePackerType != InstanceDataPackerType)
	{
		if (InInstancePackerType != InstanceDataPackerType)
		{
			InstanceDataPackerType = InInstancePackerType;
		}
		
		RefreshInstancePacker();
	}
}

void UPCGAnimBankMeshSpawnerSettings::RefreshMeshSelector()
{
	if (MeshSelectorType)
	{
		ensure(IsInGameThread());

		if (MeshSelectorParameters)
		{
		#if WITH_EDITOR
			MeshSelectorParameters->Rename(nullptr, GetTransientPackage(), REN_DontCreateRedirectors);
		#endif
			MeshSelectorParameters->MarkAsGarbage();
			MeshSelectorParameters = nullptr;
		}

		const EObjectFlags Flags = GetMaskedFlags(RF_PropagateToSubObjects);
		MeshSelectorParameters = NewObject<UPCGAnimBankMeshSelectorBase>(this, MeshSelectorType, NAME_None, Flags);
	}
	else
	{
		MeshSelectorParameters = nullptr;
	}
}

void UPCGAnimBankMeshSpawnerSettings::RefreshInstancePacker()
{
	if (InstanceDataPackerType)
	{
		ensure(IsInGameThread());

		if (InstanceDataPackerParameters)
		{
		#if WITH_EDITOR
			InstanceDataPackerParameters->Rename(nullptr, GetTransientPackage(), REN_DontCreateRedirectors);
		#endif
			InstanceDataPackerParameters->MarkAsGarbage();
			InstanceDataPackerParameters = nullptr;
		}

		const EObjectFlags Flags = GetMaskedFlags(RF_PropagateToSubObjects);
		InstanceDataPackerParameters = NewObject<UPCGAnimBankMeshInstanceDataPackerBase>(this, InstanceDataPackerType, NAME_None, Flags);
	}
	else
	{
		InstanceDataPackerParameters = nullptr;
	}
}

FPCGAnimBankMeshSpawnerContext::FPackedInstanceListData::FPackedInstanceListData() = default;
FPCGAnimBankMeshSpawnerContext::FPackedInstanceListData::~FPackedInstanceListData() = default;

#undef LOCTEXT_NAMESPACE
