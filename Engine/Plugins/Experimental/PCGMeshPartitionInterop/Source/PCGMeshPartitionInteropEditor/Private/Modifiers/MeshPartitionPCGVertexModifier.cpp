// Copyright Epic Games, Inc. All Rights Reserved.

#include "Modifiers/MeshPartitionPCGVertexModifier.h"

#include "Algo/Copy.h"
#include "Algo/Transform.h"
#include "Containers/StaticArray.h"
#include "Data/PCGBasePointData.h"
#include "GameFramework/Actor.h"
#include "Elements/Metadata/PCGMetadataElementCommon.h"
#include "Hash/PCGObjectHash.h"
#include "Helpers/PCGHelpers.h"
#include "MeshPartitionEditorModule.h" // LogMegaMeshEditor
#include "MeshPartitionMeshData.h" // FMeshData::MAX_SOURCE_UV_CHANNELS
#include "MeshPartitionModule.h" // FCustomVersion
#include "Metadata/Accessors/PCGAttributeAccessorHelpers.h"
#include "Metadata/PCGMetadataAttributeTraits.h"
#include "PCGComponent.h"
#include "PCGData.h"
#include "PCGGraph.h"
#include "PCGModule.h"
#include "PCGSubgraph.h" // FPCGInputForwardingElement
#include "PCGSubsystem.h"
#include "PrimitiveDrawingUtils.h"
#include "UObject/Package.h" 
#include "UObject/UObjectGlobals.h" // GetTransientPackage
#include "Utils/PCGValueRange.h"

#include "HAL/IConsoleManager.h"

namespace UE::MeshPartition
{
namespace MegaMeshPCGVertexModifierLocals
{
	bool bUpdateOnGraphChanges = true;
	static FAutoConsoleVariableRef CVarUpdateOnGraphChanges(
		TEXT("MegaMesh.PCGVertexModifier.UpdateOnGraphChanges"),
		bUpdateOnGraphChanges,
		TEXT("When true, reruns the modifier whenever the contained pcg graph changes."));

	float TimeoutSeconds = 20.f;
	static FAutoConsoleVariableRef CVarTimeoutSeconds(
		TEXT("MegaMesh.PCGVertexModifier.TimeoutSeconds"),
		TimeoutSeconds,
		TEXT("Amount of seconds to wait for graph to complete before failing. If set to negative number, considered unlimited."));

	float GameThreadProgressionTimeoutSeconds = 1.f;
	static FAutoConsoleVariableRef CVarIncrementTimeoutSeconds(
		TEXT("MegaMesh.PCGVertexModifier.GameThreadProgressionIncrementSeconds"),
		GameThreadProgressionTimeoutSeconds,
		TEXT("Amount of seconds to repeatedly sleep before making sure that game thread progressed, to detect situations "
			"where the modifier is indirectly causing the game thread to be stuck and therefore not progressing itself. "
			"If set to negative number, not used."));

	// Source UV channels are exchanged with the graph as FVector2D attributes named UV0 through UV6, matching the
	//  convention used by the PCG Mesh Partition Write node.
	FName GetUVAttributeName(int32 UVChannelIndex)
	{
		static const TStaticArray<FName, FMeshData::MAX_SOURCE_UV_CHANNELS> UVAttributeNames = []
		{
			TStaticArray<FName, FMeshData::MAX_SOURCE_UV_CHANNELS> Names;
			for (int32 ChannelIndex = 0; ChannelIndex < FMeshData::MAX_SOURCE_UV_CHANNELS; ++ChannelIndex)
			{
				Names[ChannelIndex] = FName(*FString::Printf(TEXT("UV%d"), ChannelIndex));
			}
			return Names;
		}();

		check(UVChannelIndex >= 0 && UVChannelIndex < FMeshData::MAX_SOURCE_UV_CHANNELS);
		return UVAttributeNames[UVChannelIndex];
	}

	bool ScheduleGraphAndWait(
		UPCGComponent* PCGComponent, const FPCGDataCollection& InputData,
		FPCGDataCollection& OutputData)
	{
		if (!PCGComponent)
		{
			return false;
		}

		UPCGGraph* Subgraph = PCGComponent->GetGraph();
		if (!Subgraph)
		{
			return false;
		}

		UPCGSubsystem* Subsystem = UPCGSubsystem::GetInstance(PCGComponent->GetWorld());
		if (!ensure(Subsystem))
		{
			return false;
		}
		const FPCGTaskId TaskId = Subsystem->ScheduleGraph(Subgraph, PCGComponent, nullptr,
			MakeShared<FPCGInputForwardingElement>(InputData),
			/*Dependencies*/{},
			/*InFromStack*/ nullptr,
			/*bAllowHierarchicalGeneration*/ false);

		Tasks::FTaskEvent CompletedEvent(TEXT("MegaMeshPCGVertexModifierLocals::ScheduleGraphAndWait_Completed"));

		// Currently this doesn't really need to be stored in a shared pointer, but we'll keep
		//  it this way in case we change the code to have a timeout.
		struct FOutputState
		{
			FPCGDataCollection Output;
			bool bDone = false;
		};
		TSharedPtr<FOutputState> OutputState = MakeShared<FOutputState>();

		FPCGScheduleGenericParams ScheduleGenericParams(
			[CompletedEvent, Subsystem, OutputStateWeak = OutputState.ToWeakPtr(), TaskId](FPCGContext*) mutable
			{
				TSharedPtr<FOutputState> OutputStatePinned = OutputStateWeak.Pin();
				if (OutputStatePinned.IsValid())
				{
					Subsystem->GetOutputData(TaskId, OutputStatePinned->Output);
					OutputStatePinned->bDone = true;
				}

				CompletedEvent.Trigger();
				return true;
			}, PCGComponent);
		ScheduleGenericParams.AbortOperation =
			[CompletedEvent, Subsystem, OutputStateWeak = OutputState.ToWeakPtr(), TaskId](FPCGContext*) mutable
			{
				CompletedEvent.Trigger();
			};
		ScheduleGenericParams.ExecutionDependencies.Add(TaskId);
		ScheduleGenericParams.bCanExecuteOnlyOnMainThread = false;
		
		FPCGTaskId TaskID = Subsystem->ScheduleGeneric(ScheduleGenericParams);

		if (GameThreadProgressionTimeoutSeconds < 0) // if we don't have to wake up over and over
		{
			if (TimeoutSeconds >= 0)
			{
				FTimespan Timeout = FTimespan::FromSeconds(TimeoutSeconds);
				if (!CompletedEvent.Wait(Timeout))
				{
					UE_LOGF(LogMegaMeshEditor, Error, "MegaMeshPCGVertexModifier had a PCG graph that timed out in execution "
						"(set by MegaMesh.PCGVertexModifier.TimeoutSeconds).");

					// It would be nice to cancel the graph here (and other failures) but this is currently awkward for two reasons: 
					//  1. Cancelling is currently done based on the PCGComponent, but we use the same one multiple times if 
					//   our modifier is applied to multiple sections.
					//  2. Cancelling is done on tick, so it seems that theoretically we could end up starting up another
					//   run before then.
				}
			}
			else
			{
				CompletedEvent.Wait();
			}
		}
		else // if GameThreadProgressionTimeoutSeconds >= 0
		{
			FTimespan IncrementTimeout = FTimespan::FromSeconds(GameThreadProgressionTimeoutSeconds);
			TSharedPtr<bool> GameThreadProgressed = MakeShared<bool>(false);
			
			// Used if also using TimeoutSeconds
			FDateTime StartTime = FDateTime::UtcNow();

			while (true)
			{
				*GameThreadProgressed = false;
				ExecuteOnGameThread(UE_SOURCE_LOCATION, [GameThreadProgressed] { *GameThreadProgressed = true; });

				if (CompletedEvent.Wait(IncrementTimeout))
				{
					break;
				}
				if (!*GameThreadProgressed)
				{
					UE_LOGF(LogMegaMeshEditor, Error, "MegaMeshPCGVertexModifier detected that game thread did not "
						"progress in time increment (set by MegaMesh.PCGVertexModifier.GameThreadProgressionIncrementSeconds), "
						"which would prevent modifier progress.");
					break;
				}
				if (TimeoutSeconds >= 0 && (FDateTime::UtcNow() - StartTime).GetTotalSeconds() >= TimeoutSeconds)
				{
					UE_LOGF(LogMegaMeshEditor, Error, "MegaMeshPCGVertexModifier had a PCG graph that timed out in execution "
						"(set by MegaMesh.PCGVertexModifier.TimeoutSeconds).");
					break;
				}
			}
		}

		if (OutputState->bDone)
		{
			OutputData = OutputState->Output;
		}

		// If something went wrong above and we timed out without triggering the completed event, we still 
		//  need to trigger the completed event or else its destructor will complain. This seems to happen
		//  when switching levels, probably by causing the generic function above to not be run.
		if (!CompletedEvent.IsCompleted())
		{
			CompletedEvent.Trigger();
		}

		return OutputState->bDone;
	}

	class FBackgroundOp : public MeshPartition::IModifierBackgroundOp
	{
	public:
		FBackgroundOp(const FName& InOperationName) : MeshPartition::IModifierBackgroundOp(InOperationName) {}

		FBox GlobalBounds;
		MeshPartition::EPCGVertexModifierBoundsType BoundsType;
		float Radius;
		double CylinderHeight;
		FVector3d BoxDimensions;
		TArray<MeshPartition::FChannelName> WeightChannelNames;
		TArray<int32> UVChannelIndices;
		FTransform ComponentToWorld;
		// TODO: It is generally unsafe to use UObjects on a background thread, but I believe this only gets used as a 
		//  key when interacting with PCG. Still, would be nice to not have this here.
		UPCGComponent* PCGComponent;
		Geometry::FAxisAlignedBox3d WorldBounds;
		FString PackageName;
		FString ActorName;

		virtual void GetInstancesInBounds(const FBox& InBounds, TArray<FInstanceInfo>& OutInstanceInfos) const override;
		virtual void ApplyModifications(MeshPartition::FMeshView& InMeshView, const FTransform3d& InTransform,
			const FInstanceInfo& InInstanceInfo) const override;

		// Generate a new random guid before submitting any code changes to the op
		static FGuid GetCodeVersionKey()
		{
			static FGuid VersionKey(TEXT("b3f1c7d2-5e84-4a9b-9c61-2d7e0a4f8b13"));
			return VersionKey;
		}

		virtual bool DisableDDCWrite() const override { return true; }
	};
}

UPCGVertexModifier::UPCGVertexModifier()
{
	using namespace MegaMeshPCGVertexModifierLocals;

	PCGComponent = CreateDefaultSubobject<UPCGComponent>(TEXT("PCG Component"));
	// TODO: When the PCG API makes it simpler, we will likely want to switch to holding a graph directly
	//  like this instead:
	//GraphInstance = CreateDefaultSubobject<UPCGGraphInstance>(TEXT("PCGGraphInstance"));

	UPCGGraphInstance* GraphInstance = PCGComponent->GetGraphInstance();
	if (GraphInstance)
	{
		GraphInstance->OnGraphChangedDelegate.AddWeakLambda(this, [this](UPCGGraphInterface* GraphInterface, EPCGChangeType ChangeType)
		{
			if (!bUpdateOnGraphChanges || ChangeType == EPCGChangeType::Cosmetic || ChangeType == EPCGChangeType::None)
			{
				return;
			}

			OnChanged(ComputeBounds(), EChangeType::StateChange);
		});
	}
}

void UPCGVertexModifier::Serialize(FArchive& Ar)
{
	Super::Serialize(Ar);

	const FName ParentPreviousDefaultType = TEXT("Misc");
	if (Ar.IsLoading()
		&& GetLinkerCustomVersion(UE::MeshPartition::FCustomVersion::GUID) < UE::MeshPartition::FCustomVersion::DefaultPriorityLayerSetToNone
		&& GetType() == ParentPreviousDefaultType) // Super::Serialize would set default to this
	{
		const FName PreviousModifierDefaultType = TEXT("CustomVertexModifier");
		SetType(PreviousModifierDefaultType);
	}
}

UPCGGraphInstance* UPCGVertexModifier::GetPCGGraphInstance()
{
	return PCGComponent ? PCGComponent->GetGraphInstance() : nullptr;
}

void UPCGVertexModifier::DestroyComponent(bool bPromoteChildren)
{
	// Make sure our subobject doesn't stick around. No need to unregister from OnGraphChangedDelegate, as
	//  it will not be triggered when the subobject is dead, and not unregistering works better for undo.
	if (IsValid(PCGComponent))
	{
		PCGComponent->Modify();
		PCGComponent->DestroyComponent(false);
		PCGComponent = nullptr;
	}

	Super::DestroyComponent(bPromoteChildren);
}

TArray<FBox> UPCGVertexModifier::ComputeBounds() const
{
	return { FBox(GetWorldBounds()) };
}

TSharedPtr<const MeshPartition::IModifierBackgroundOp> UPCGVertexModifier::CreateBackgroundOp(const MeshPartition::EBuildType InBuildType) const
{
	using namespace MegaMeshPCGVertexModifierLocals;

	if (!ensure(PCGComponent))
	{
		return nullptr;
	}

	UPCGGraph* Subgraph = PCGComponent->GetGraph();
	if (!Subgraph)
	{
		return nullptr;
	}

	TSharedPtr<FBackgroundOp> Op = MakeShared<FBackgroundOp>(GetFName());
	Op->GlobalBounds = ComputeCombinedBounds();
	Op->BoundsType = BoundsType;
	Op->Radius = Radius;
	Op->CylinderHeight = CylinderHeight;
	Op->BoxDimensions = BoxDimensions;
	Op->WeightChannelNames = GetUsedWeightChannelNames();
	Op->UVChannelIndices = GetUsedUVChannelIndices();
	Op->ComponentToWorld = GetComponentToWorld();
	Op->PCGComponent = PCGComponent;
	Op->WorldBounds = GetWorldBounds();
	Op->PackageName = GetNameSafe(GetPackage());
	Op->ActorName = GetNameSafe(GetAttachmentRootActor());

	return Op;
}

void MegaMeshPCGVertexModifierLocals::FBackgroundOp::ApplyModifications(MeshPartition::FMeshView& InMeshView, const FTransform3d& InTransform, 
	const FInstanceInfo& InInstanceDesc) const
{
	using namespace MegaMeshPCGVertexModifierLocals;

	// Helper to determine whether point is in bounds
	TFunction<bool(const FVector3d& LocalPosition)>IsPointWithinBounds = [](const FVector3d& LocalPosition) { return false; };	
	switch (BoundsType)
	{
	case MeshPartition::EPCGVertexModifierBoundsType::Box:
		IsPointWithinBounds = [BoxExtents = BoxDimensions / 2](const FVector3d& LocalPosition)
		{
			for (int Dimension = 0; Dimension < 3; ++Dimension)
			{
				if (FMath::Abs(LocalPosition[Dimension]) > BoxExtents[Dimension])
				{
					return false;
				}
			}
			return true;
		};
		break;
	case MeshPartition::EPCGVertexModifierBoundsType::Cylinder:
		IsPointWithinBounds = [RadiusSqr = Radius * Radius, HalfHeight = CylinderHeight/2](const FVector3d& LocalPosition)
		{
			if (FMath::Abs(LocalPosition.Z) > HalfHeight)
			{
				return false;
			}
			double SquaredDistance = LocalPosition.X * LocalPosition.X + LocalPosition.Y * LocalPosition.Y;
			return SquaredDistance <= RadiusSqr;
		};
		break;
	}

	// PCG input data
	// Note: we're creating a uobject on a background thread. We have to be careful here: need to
	//  make sure that GC is not running, and will need to clear the Async flag off of the object
	//  at the end so that it is garbage collectible.
	UPCGBasePointData* PointData = nullptr;
	if (UClass* ClassToInstantiate = FPCGContext::GetDefaultPointDataClass().Get())
	{
		FGCScopeGuard GCScopeGuard;
		PointData = NewObject<UPCGBasePointData>(GetTransientPackage(), ClassToInstantiate);
	}
	if (!PointData)
	{
		ensure(false);
		return;
	}
	ON_SCOPE_EXIT
	{ 
		if (ensure(PointData->HasAnyInternalFlags(EInternalObjectFlags::Async)))
		{
			PointData->ClearInternalFlags(EInternalObjectFlags::Async);
			ForEachObjectWithOuter(PointData, [&PointData](UObject* SubObject)
			{
				SubObject->ClearInternalFlags(EInternalObjectFlags::Async);
			}, EGetObjectsFlags::IncludeNestedObjects);
		}
	};

	// All the information will be gathered for all the points and updated on our PCG
	//  inputs all at once.
	TArray<FVector3d> PointWorldPositions;
	TArray<int32> ModifiedPointIndices; // 1:1 with PointWorldPositions
	
	// WeightChannelNames not including any that are None
	TArray<FName> FilteredChannelNames;
	// Outer array is 1:1 to FilteredChannelNames, inner is 1:1 with Points
	TArray<TArray<float>> WeightChannelData;
	UPCGMetadata* Metadata = PointData->MutableMetadata();
	for (const MeshPartition::FChannelName& Channel : WeightChannelNames)
	{
		if (!PCGMetadataElementCommon::ClearOrCreateAttribute<float>(Metadata, Channel.GetName()))
		{
			continue;
		}
		FilteredChannelNames.Add(Channel.GetName());
		WeightChannelData.Emplace();
	}

	TArray<int32> FilteredUVChannelIndices;
	TArray<FName> UVAttributeNames;
	TArray<TArray<FVector2D>> UVChannelData;
	for (int32 UVChannelIndex : UVChannelIndices)
	{
		const FName AttributeName = GetUVAttributeName(UVChannelIndex);
		if (FilteredChannelNames.Contains(AttributeName))
		{
			UE_LOGF(LogMegaMeshEditor, Warning, "MegaMeshPCGVertexModifier source UV channel %d conflicts with weight channel \"%ls\" "
				"and will be ignored. (Package: %ls, Actor: %ls)", UVChannelIndex, *AttributeName.ToString(), *PackageName, *ActorName);
			continue;
		}
		if (!PCGMetadataElementCommon::ClearOrCreateAttribute<FVector2D>(Metadata, AttributeName))
		{
			continue;
		}
		FilteredUVChannelIndices.Add(UVChannelIndex);
		UVAttributeNames.Add(AttributeName);
		UVChannelData.Emplace();
	}

	// Gather all the relevant vertices
	for (int VertexIndex = 0; VertexIndex < InMeshView.VertexCount(); ++VertexIndex)
	{
		FVector3d MeshVertexPosition = InMeshView.GetVertexPos(VertexIndex);
		FVector3d WorldPosition = InTransform.TransformPosition(MeshVertexPosition);
		if (!IsPointWithinBounds(ComponentToWorld.InverseTransformPosition(WorldPosition)))
		{
			continue;
		}

		ModifiedPointIndices.Add(VertexIndex);
		PointWorldPositions.Add(WorldPosition);

		// Prep the weight inputs for this vert
		for (int32 ChannelIndex = 0; ChannelIndex < FilteredChannelNames.Num(); ++ChannelIndex)
		{
			WeightChannelData[ChannelIndex].Add(
				InMeshView.GetVertexAttributeWeight(FilteredChannelNames[ChannelIndex], VertexIndex));
		}

		// Prep the source UV inputs for this vert
		for (int32 UVIndex = 0; UVIndex < FilteredUVChannelIndices.Num(); ++UVIndex)
		{
			UVChannelData[UVIndex].Add(FVector2D(InMeshView.GetVertexUV(VertexIndex, FilteredUVChannelIndices[UVIndex])));
		}
	}

	if (ModifiedPointIndices.IsEmpty())
	{
		// This means all vertices were outside of our local bounds. This can happen if our bounds are diagonal
		//  with respect to the world coordinate axes, and sections are contained in the non-covered corner regions
		//  of the axis aligned bounds.
		return;
	}

	// Place all the relevant world vertex positions into our pcg input data
	PointData->SetNumPoints(PointWorldPositions.Num(), /*bInitializeValues=*/false);
	TPCGValueRange<FTransform> TransformRange = PointData->GetTransformValueRange();
	TPCGValueRange<int32> SeedRange = PointData->GetSeedValueRange();
	TPCGValueRange<int64> MetadataEntryRange = PointData->GetMetadataEntryValueRange();
	for (int32 PointIndex = 0; PointIndex < PointWorldPositions.Num(); ++PointIndex)
	{
		TransformRange[PointIndex] = FTransform(PointWorldPositions[PointIndex]);
		SeedRange[PointIndex] = PCGHelpers::ComputeSeedFromPosition(PointWorldPositions[PointIndex]);
		MetadataEntryRange[PointIndex] = PCGInvalidEntryKey;
	}

	// Update the weight attributes on our pcg input
	FPCGAttributePropertyInputSelector Selector;
	for (int32 ChannelIndex = 0; ChannelIndex < FilteredChannelNames.Num(); ++ChannelIndex)
	{
		Selector.Update(FilteredChannelNames[ChannelIndex].ToString());
		if (!ensure(Selector.IsValid()))
		{
			continue;
		}

		TUniquePtr<IPCGAttributeAccessor> Accessor = PCGAttributeAccessorHelpers::CreateAccessor(PointData, Selector);
		TUniquePtr<IPCGAttributeAccessorKeys> Keys = PCGAttributeAccessorHelpers::CreateKeys(PointData, Selector);
		ensure(Accessor && Keys 
			&& Accessor->SetRange<float>(WeightChannelData[ChannelIndex], 0, *Keys));
	}

	// Update the source UV attributes on our pcg input
	for (int32 UVIndex = 0; UVIndex < FilteredUVChannelIndices.Num(); ++UVIndex)
	{
		Selector.SetAttributeName(UVAttributeNames[UVIndex]);

		TUniquePtr<IPCGAttributeAccessor> Accessor = PCGAttributeAccessorHelpers::CreateAccessor(PointData, Selector);
		TUniquePtr<IPCGAttributeAccessorKeys> Keys = PCGAttributeAccessorHelpers::CreateKeys(PointData, Selector);
		ensure(Accessor && Keys
			&& Accessor->SetRange<FVector2D>(UVChannelData[UVIndex], 0, *Keys));
	}
	
	FPCGDataCollection InputData;
	FPCGTaggedData& TaggedData = InputData.TaggedData.Emplace_GetRef();
	TaggedData.Data = PointData;
	TaggedData.Pin = PCGPinConstants::DefaultInputLabel;

	FPCGDataCollection OutputData;

	bool bSuccessful = ScheduleGraphAndWait(PCGComponent, InputData, OutputData);
	if (!bSuccessful)
	{
		UE_LOGF(LogMegaMeshEditor, Warning, "MegaMeshPCGVertexModifier had a PCG graph that could not be executed. "
			"(Package: %ls, Actor: %ls)", *PackageName, *ActorName);
	}

	// Early out if we failed to get ouptut out, or it failed to match what we expected
	if (OutputData.TaggedData.Num() != 1)
	{
		UE_LOGF(LogMegaMeshEditor, Warning, "MegaMeshPCGVertexModifier got incorrect number of point data objects. "
			"(Package: %ls, Actor: %ls)", *PackageName, *ActorName);
		return;
	}
	FPCGTaggedData& OutputTaggedData = OutputData.TaggedData[0];
	const UPCGBasePointData* OutputPointData = Cast<UPCGBasePointData>(OutputTaggedData.Data);
	if (!OutputPointData)
	{
		UE_LOGF(LogMegaMeshEditor, Warning, "MegaMeshPCGVertexModifier got incorrect type of output data. "
			"(Package: %ls, Actor: %ls)", *PackageName, *ActorName);
		return;
	}
	const TConstPCGValueRange<FTransform> OutputTransforms = OutputPointData->GetConstTransformValueRange();
	if (OutputTransforms.Num() != ModifiedPointIndices.Num())
	{
		UE_LOGF(LogMegaMeshEditor, Warning, "MegaMeshPCGVertexModifier had a mismatch between number of input and output points. "
			"(Package: %ls, Actor: %ls)", *PackageName, *ActorName);
		return;
	}

	// Unpack our weight information so we can go ahead and use it in the loop over vertices below
	for (int32 ChannelIndex = 0; ChannelIndex < FilteredChannelNames.Num(); ++ChannelIndex)
	{
		Selector.Update(FilteredChannelNames[ChannelIndex].ToString());
		if (!ensure(Selector.IsValid()))
		{
			continue;
		}

		TUniquePtr<const IPCGAttributeAccessor> Accessor = PCGAttributeAccessorHelpers::CreateConstAccessor(OutputPointData, Selector);
		TUniquePtr<const IPCGAttributeAccessorKeys> Keys = PCGAttributeAccessorHelpers::CreateConstKeys(OutputPointData, Selector);

		if (!Accessor || !Keys || !Accessor->GetRange<float>(WeightChannelData[ChannelIndex], 0, *Keys, EPCGAttributeAccessorFlags::AllowBroadcastAndConstructible))
		{
			UE_LOGF(LogMegaMeshEditor, Warning, "MegaMeshPCGVertexModifier was unable to extract vertex attribute \"%ls\" "
				"from output data. (Package: %ls, Actor: %ls)", *FilteredChannelNames[ChannelIndex].ToString(),
				*PackageName, *ActorName);
		}
	}

	// Unpack our source UV information
	for (int32 UVIndex = 0; UVIndex < FilteredUVChannelIndices.Num(); ++UVIndex)
	{
		Selector.SetAttributeName(UVAttributeNames[UVIndex]);

		TUniquePtr<const IPCGAttributeAccessor> Accessor = PCGAttributeAccessorHelpers::CreateConstAccessor(OutputPointData, Selector, /*bQuiet=*/ true);
		TUniquePtr<const IPCGAttributeAccessorKeys> Keys = PCGAttributeAccessorHelpers::CreateConstKeys(OutputPointData, Selector);

		TArray<FVector2D>& UVValues = UVChannelData[UVIndex];
		const bool bValid = Accessor && Keys && Keys->GetNum() == UVValues.Num() && Accessor->GetRange<FVector2D>(UVValues, 0, *Keys, EPCGAttributeAccessorFlags::StrictType);

		if (!bValid)
		{
			UE_LOGF(LogMegaMeshEditor, Warning, "MegaMeshPCGVertexModifier is omitting source UV channel \"%ls\": the output data is "
				"missing the FVector2D attribute, has an incompatible type."
				"(Package: %ls, Actor: %ls)", *UVAttributeNames[UVIndex].ToString(), *PackageName, *ActorName);

			UVValues.Reset();
		}
	}

	// Finally update the vertices
	for (int32 i = 0; i < OutputTransforms.Num(); ++i)
	{
		int32 VertexIndex = ModifiedPointIndices[i];

		FVector3d NewWorldPosition = OutputTransforms[i].GetLocation();

		// TODO: Is it worth clamping in local space? It seems more proper, but would require a couple extra transformations
		NewWorldPosition = WorldBounds.Clamp(NewWorldPosition);

		FVector3d NewMeshPosition = InTransform.InverseTransformPosition(NewWorldPosition);

		InMeshView.SetVertexPos(VertexIndex, NewMeshPosition);

		for (int32 ChannelIndex = 0; ChannelIndex < FilteredChannelNames.Num(); ++ChannelIndex)
		{
			InMeshView.SetVertexAttributeWeight(FilteredChannelNames[ChannelIndex], VertexIndex,
				WeightChannelData[ChannelIndex][i]);
		}

		for (int32 UVIndex = 0; UVIndex < FilteredUVChannelIndices.Num(); ++UVIndex)
		{
			if (UVChannelData[UVIndex].IsEmpty())
			{
				continue;
			}
			InMeshView.SetVertexUV(VertexIndex, FVector2f(UVChannelData[UVIndex][i]), FilteredUVChannelIndices[UVIndex]);
		}
	}
}

Geometry::FAxisAlignedBox3d UPCGVertexModifier::GetWorldBounds() const
{
	FVector3d Extents = FVector3d::ZeroVector;
	switch (BoundsType)
	{
	case MeshPartition::EPCGVertexModifierBoundsType::Box:
		Extents = BoxDimensions / 2;
		break;
	case MeshPartition::EPCGVertexModifierBoundsType::Cylinder:
		Extents = FVector3d(Radius, Radius, CylinderHeight);
		break;
	}
	Geometry::FAxisAlignedBox3d LocalBounds(-Extents, Extents);
	return Geometry::FAxisAlignedBox3d(LocalBounds, GetComponentToWorld());
}

void MegaMeshPCGVertexModifierLocals::FBackgroundOp::GetInstancesInBounds(const FBox& InBounds,
	TArray<MeshPartition::IModifierBackgroundOp::FInstanceInfo>& OutInstanceInfos) const
{
	if (!AddDefaultInstanceIfIntersects(GlobalBounds, InBounds, OutInstanceInfos))
	{
		return;
	}

	FInstanceInfo& Info = OutInstanceInfos.Last();
	if (!WeightChannelNames.IsEmpty())
	{
		Info.ReadViewComponents |= EMeshViewComponents::VertexAttributeWeight;
		Info.WriteViewComponents |= EMeshViewComponents::VertexAttributeWeight;
		Algo::Transform(WeightChannelNames, Info.UsedChannels, [](const MeshPartition::FChannelName& Channel) { return Channel.GetName(); });
	}

	if (!UVChannelIndices.IsEmpty())
	{
		Info.ReadViewComponents |= EMeshViewComponents::VertexUVs;
		Info.WriteViewComponents |= EMeshViewComponents::VertexUVs;
		Info.WrittenUVChannels.Append(UVChannelIndices);
	}
}

TArray<MeshPartition::FChannelName> UPCGVertexModifier::GetUsedWeightChannelNames() const
{
	TArray<MeshPartition::FChannelName> Result;
	Algo::CopyIf(WeightChannelNames, Result, [](const MeshPartition::FChannelName& Channel) { return !Channel.IsNone(); });
	return Result;
}

TArray<int32> UPCGVertexModifier::GetUsedUVChannelIndices() const
{
	TArray<int32> Result;
	Result.Reserve(UVChannelIndices.Num());
	for (int32 UVChannelIndex : UVChannelIndices)
	{
		if (UVChannelIndex >= 0 && UVChannelIndex < FMeshData::MAX_SOURCE_UV_CHANNELS)
		{
			Result.AddUnique(UVChannelIndex);
		}
	}
	return Result;
}

void UPCGVertexModifier::DrawVisualization(const FSceneView* View, FPrimitiveDrawInterface* PDI) const
{
	FColor LocalBoundsColor = FColor::Yellow;
	float BoundsThickness = 1;
	float DepthBias = 1;
	bool bScreenSpace = true;

	if (bDrawAffectedRegion)
	{
		if (BoundsType == MeshPartition::EPCGVertexModifierBoundsType::Cylinder)
		{
			FQuat Rotation = GetComponentToWorld().GetRotation();
			DrawWireCylinder(PDI, GetComponentToWorld().GetLocation(),
				Rotation.GetAxisX(), Rotation.GetAxisY(), Rotation.GetAxisZ(),
				LocalBoundsColor, Radius, CylinderHeight / 2, 16, 
				SDPG_World, BoundsThickness, DepthBias, bScreenSpace);
		}
		else
		{
			FBox BoxToDraw(-BoxDimensions / 2, BoxDimensions / 2);
			DrawWireBox(PDI, GetComponentToWorld().ToMatrixWithScale(), BoxToDraw,
				LocalBoundsColor, SDPG_World, BoundsThickness, DepthBias, bScreenSpace);
		}
	}
}

void UPCGVertexModifier::SetBoundsBox(const FVector& InBoxDimensions)
{
	BoundsType = MeshPartition::EPCGVertexModifierBoundsType::Box;
	BoxDimensions = InBoxDimensions;
}

void UPCGVertexModifier::SetBoundsCylinder(double InRadius, double InHeight)
{
	BoundsType = MeshPartition::EPCGVertexModifierBoundsType::Cylinder;
	Radius = InRadius;
	CylinderHeight = InHeight;
}

void UPCGVertexModifier::GatherDependencies(MeshPartition::IDependencyInterface& InDependencyContext) const
{
	Super::GatherDependencies(InDependencyContext);
	InDependencyContext += BoundsType;
	InDependencyContext += Radius;
	InDependencyContext += CylinderHeight;
	InDependencyContext += BoxDimensions;
	InDependencyContext += GetUsedWeightChannelNames();
	InDependencyContext += GetUsedUVChannelIndices();

	UPCGGraphInstance* GraphInstance = PCGComponent ? PCGComponent->GetGraphInstance() : nullptr;
	const bool bHasGraph = GraphInstance && GraphInstance->GetGraph();
	if (bHasGraph)
	{
		InDependencyContext += PCGComponent->Seed;

		// Use the PCG graph object hashing system to detect changes to the graph and subgraphs.
		// NOTE: soft references and most external objects are hashed by path only (content changes are ignored).
		FPCGObjectHash* GraphHash = FPCGModule::GetConstObjectHashFactory().GetOrCreateObjectHash(GraphInstance);
		checkf(GraphHash, TEXT("PCG graph instances must support object hashing."));
		InDependencyContext += GraphHash->GetHash().Hash;

		// #todo [roey]: This is currently a stop-gap fix to try to include the graph package asset at least as a package dependency.
		// The package dependency system needs to be augmented and for specific package types we should forward the hash to use the correct implementation, in this case it would use the above FPCGObjectHash on the graph asset.
		InDependencyContext.AddPackageDependency(GraphInstance, MeshPartition::EDependencyFlags::RecurseOnPackageDependencies);
	}
}

FGuid UPCGVertexModifier::GetCodeVersionKey() const
{
	return MegaMeshPCGVertexModifierLocals::FBackgroundOp::GetCodeVersionKey();
}
}