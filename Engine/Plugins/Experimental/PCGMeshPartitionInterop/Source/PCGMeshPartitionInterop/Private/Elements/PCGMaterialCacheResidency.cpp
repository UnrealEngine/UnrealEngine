// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Elements/PCGMaterialCacheResidency.h"

#include "PCGGraphExecutionStateInterface.h"
#include "PCGManagedResourceContainer.h"
#include "PCGModule.h"
#include "PCGParamData.h"
#include "PCGPin.h"
#include "Data/PCGMeshTerrainSectionData.h"
#include "Metadata/PCGMetadataAttributeTpl.h"
#include "Metadata/Accessors/IPCGAttributeAccessor.h"
#include "Metadata/Accessors/PCGAttributeAccessorHelpers.h"
#include "Utils/PCGLogErrors.h"
#include "MaterialCache/MaterialCacheVirtualTexture.h"
#include "MeshPartitionCompiledSection.h"
#include "GameFramework/Actor.h"

#if WITH_EDITOR
#include "MeshPartitionPreviewSection.h"
#endif // WITH_EDITOR

#include UE_INLINE_GENERATED_CPP_BY_NAME(PCGMaterialCacheResidency)

#define LOCTEXT_NAMESPACE "PCGMaterialCacheResidencyElement"

static constexpr float GPCGMaterialCacheResidencyMaxTimeoutSeconds = 10.0f;

static const FName GPCGMaterialCacheResidencySectionAttribute             = TEXT("Section");
static const FName GPCGMaterialCacheResidencyTextureIndexAttribute        = TEXT("TextureIndex");
static const FName GPCGMaterialCacheResidencyStatusAttribute              = TEXT("Status");
static const FName GPCGMaterialCacheResidencyTileCountAttribute           = TEXT("TileCount");
static const FName GPCGMaterialCacheResidencyResidentTileCountAttribute   = TEXT("ResidentTileCount");
static const FName GPCGMaterialCacheResidencyFinestResidentLevelAttribute = TEXT("FinestResidentLevel");

static const TArray<TObjectPtr<UMaterialCacheVirtualTexture>>* GetSectionMaterialCacheTextures(AActor* SectionActor)
{
	if (UE::MeshPartition::ACompiledSection* Compiled = Cast<UE::MeshPartition::ACompiledSection>(SectionActor))
	{
		return &Compiled->GetMaterialCacheTextures();
	}

#if WITH_EDITOR
	if (UE::MeshPartition::APreviewSection* Preview = Cast<UE::MeshPartition::APreviewSection>(SectionActor))
	{
		return &Preview->GetMaterialCacheTextures();
	}
#endif // WITH_EDITOR

	return nullptr;
}

static const TCHAR* MaterialCacheResidencyStatusToString(EMaterialCacheResidencyStatus Status)
{
	switch (Status)
	{
	case EMaterialCacheResidencyStatus::Pending:                 return TEXT("Pending");
	case EMaterialCacheResidencyStatus::Completed:               return TEXT("Completed");
	case EMaterialCacheResidencyStatus::Resident:                return TEXT("Resident");
	case EMaterialCacheResidencyStatus::TimedOut:                return TEXT("TimedOut");
	case EMaterialCacheResidencyStatus::Released:                return TEXT("Released");
	case EMaterialCacheResidencyStatus::Invalidated:             return TEXT("Invalidated");
	case EMaterialCacheResidencyStatus::RejectedNoAllocation:    return TEXT("RejectedNoAllocation");
	case EMaterialCacheResidencyStatus::RejectedInvalidRegion:   return TEXT("RejectedInvalidRegion");
	case EMaterialCacheResidencyStatus::RejectedLevelOutOfRange: return TEXT("RejectedLevelOutOfRange");
	case EMaterialCacheResidencyStatus::RejectedRegionTooLarge:  return TEXT("RejectedRegionTooLarge");
	default:                                                     return TEXT("RejectedPinBudget");
	}
}

template <typename ValueType>
static bool ReadPCGMaterialCacheResidencyAttribute(const UPCGData* Data, FName Name, int32 Count, TArray<ValueType>& OutValues)
{
	FPCGAttributePropertyInputSelector Selector;
	Selector.SetAttributeName(Name);

	TUniquePtr<const IPCGAttributeAccessor>     Accessor = PCGAttributeAccessorHelpers::CreateConstAccessor(Data, Selector, true);
	TUniquePtr<const IPCGAttributeAccessorKeys> Keys     = PCGAttributeAccessorHelpers::CreateConstKeys(Data, Selector);

	OutValues.SetNumZeroed(Count);

	return Accessor && Keys && Accessor->GetRange<ValueType>(OutValues, 0, *Keys, EPCGAttributeAccessorFlags::AllowBroadcastAndConstructible);
}

static TArray<UE::MeshPartition::FPCGMaterialCacheResidencyRegion> GetPCGMaterialCacheResidencyRegions(FPCGContext* Context, const UE::MeshPartition::FPCGMaterialCacheResidencyRequest& Request, int32 SectionCount)
{
	using namespace UE::MeshPartition;

	TArray<UE::MeshPartition::FPCGMaterialCacheResidencyRegion> Regions;
	const TArray<FPCGTaggedData> RegionInputs = Context->InputData.GetInputsByPin(PCGMaterialCacheResidencyConstants::RegionsLabel);

	// No regions? The settings region on every section
	if (RegionInputs.IsEmpty())
	{
		const FBox2f UVRegion = MakePCGMaterialCacheResidencyRegion(Request.UVMin, Request.UVMax);

		for (int32 SectionIndex = 0; SectionIndex < SectionCount; SectionIndex++)
		{
			Regions.Add({ SectionIndex, UVRegion });
		}

		return Regions;
	}

	for (const FPCGTaggedData& Input : RegionInputs)
	{
		const UPCGData* Data = Input.Data.Get();
		TUniquePtr<const IPCGAttributeAccessorKeys> Keys = Data ? PCGAttributeAccessorHelpers::CreateConstKeys(Data, FPCGAttributePropertyInputSelector()) : nullptr;
		const int32 RowCount = Keys ? Keys->GetNum() : 0;

		TArray<int32>     SectionIndices;
		TArray<FVector2D> UVMins;
		TArray<FVector2D> UVMaxs;

		// Missing section index means the first section
		ReadPCGMaterialCacheResidencyAttribute(Data, PCGMaterialCacheResidencyConstants::SectionIndexAttribute, RowCount, SectionIndices);

		if (!ReadPCGMaterialCacheResidencyAttribute(Data, PCGMaterialCacheResidencyConstants::UVMinAttribute, RowCount, UVMins)
			|| !ReadPCGMaterialCacheResidencyAttribute(Data, PCGMaterialCacheResidencyConstants::UVMaxAttribute, RowCount, UVMaxs))
		{
			PCGLog::LogWarningOnGraph(LOCTEXT("InvalidRegions", "Regions need UVMin and UVMax attributes."), Context);
			continue;
		}

		for (int32 RowIndex = 0; RowIndex < RowCount; RowIndex++)
		{
			if (!SectionIndices.IsValidIndex(RowIndex) || SectionIndices[RowIndex] < 0 || SectionIndices[RowIndex] >= SectionCount)
			{
				PCGLog::LogWarningOnGraph(FText::Format(LOCTEXT("InvalidRegionSection", "Region {0} refers to a section that is not an input."), RowIndex), Context);
				continue;
			}

			Regions.Add({ SectionIndices[RowIndex], MakePCGMaterialCacheResidencyRegion(UVMins[RowIndex], UVMaxs[RowIndex]) });
		}
	}

	return Regions;
}

bool UE::MeshPartition::UPCGManagedMaterialCacheResidency::Release(bool bHardRelease, TSet<TSoftObjectPtr<AActor>>& OutActorsToDelete)
{
	// Soft releases keep the pins until the regenerated graph has pinned its own
	if (bHardRelease)
	{
		Pins.Empty();
	}

	return Super::Release(bHardRelease, OutActorsToDelete);
}

#if WITH_EDITOR
FText UE::MeshPartition::UPCGMaterialCacheResidencySettings::GetDefaultNodeTitle() const
{
	return LOCTEXT("NodeTitle", "Material Cache Residency");
}

FText UE::MeshPartition::UPCGMaterialCacheResidencySettings::GetNodeTooltipText() const
{
	return LOCTEXT("NodeTooltip", "Queries, requests or pins material cache virtual texture residency. Does not complete until every request has resolved, so downstream nodes only run once the pages are there.");
}
#endif // WITH_EDITOR

TArray<FPCGPinProperties> UE::MeshPartition::UPCGMaterialCacheResidencySettings::InputPinProperties() const
{
	TArray<FPCGPinProperties> PinProperties;
	FPCGPinProperties& InputPin = PinProperties.Emplace_GetRef(PCGPinConstants::DefaultInputLabel, FPCGDataTypeInfoMeshTerrainSection::AsId());
	InputPin.SetRequiredPin();

	PinProperties.Emplace(PCGMaterialCacheResidencyConstants::RegionsLabel, FPCGDataTypeInfoParam::AsId());

	return PinProperties;
}

TArray<FPCGPinProperties> UE::MeshPartition::UPCGMaterialCacheResidencySettings::OutputPinProperties() const
{
	TArray<FPCGPinProperties> PinProperties;
	PinProperties.Emplace(PCGPinConstants::DefaultOutputLabel, FPCGDataTypeInfoMeshTerrainSection::AsId());

	// Sampling runs off the query's surface output, so downstream waits on this pin instead
	FPCGPinProperties& DependencyPin = PinProperties.Emplace_GetRef(
		PCGPinConstants::DefaultExecutionDependencyLabel,
		EPCGDataType::Any,
		true,
		true
	);
	DependencyPin.Usage = EPCGPinUsage::DependencyOnly;

	FPCGPinProperties& ResultPin = PinProperties.Emplace_GetRef(PCGMaterialCacheResidencyConstants::ResultLabel, FPCGDataTypeInfoParam::AsId());
	ResultPin.bAllowMultipleData = false;
#if WITH_EDITORONLY_DATA
	ResultPin.Tooltip = LOCTEXT("ResultPinTooltip", "One entry per material cache texture, describing what was found.");
#endif // WITH_EDITORONLY_DATA

	return PinProperties;
}

FPCGElementPtr UE::MeshPartition::UPCGMaterialCacheResidencySettings::CreateElement() const
{
	return MakeShared<FPCGMaterialCacheResidencyElement>();
}

void UE::MeshPartition::FPCGMaterialCacheResidencyContext::AddExtraStructReferencedObjects(FReferenceCollector& Collector)
{
	if (ResultData)
	{
		Collector.AddReferencedObject(ResultData);
	}
}

bool UE::MeshPartition::FPCGMaterialCacheResidencyElement::ExecuteInternal(FPCGContext* InContext) const
{
	TRACE_CPUPROFILER_EVENT_SCOPE(FPCGMaterialCacheResidencyElement::ExecuteInternal);

	FPCGMaterialCacheResidencyContext* Context = static_cast<FPCGMaterialCacheResidencyContext*>(InContext);
	const UPCGMaterialCacheResidencySettings* Settings = Context->GetInputSettings<UPCGMaterialCacheResidencySettings>();
	check(Settings);

	const TArray<FPCGTaggedData> Inputs = Context->InputData.GetInputsByPin(PCGPinConstants::DefaultInputLabel);

	// Issue one request per material cache texture
	if (!Context->bRequestsIssued)
	{
		Context->bRequestsIssued = true;

		for (const UE::MeshPartition::FPCGMaterialCacheResidencyRegion& Region : GetPCGMaterialCacheResidencyRegions(Context, Settings->Request, Inputs.Num()))
		{
			const UPCGMeshTerrainSectionData* SectionData = Cast<UPCGMeshTerrainSectionData>(Inputs[Region.SectionIndex].Data.Get());
			if (!SectionData)
			{
				continue;
			}

			AActor* SectionActor = SectionData->GetSectionActor();
			if (!SectionActor)
			{
				PCGLog::LogWarningOnGraph(LOCTEXT("InvalidActor", "Input section actor is not valid."), Context);
				continue;
			}

			const TArray<TObjectPtr<UMaterialCacheVirtualTexture>>* Textures = GetSectionMaterialCacheTextures(SectionActor);
			if (!Textures)
			{
				PCGLog::LogWarningOnGraph(
					FText::Format(LOCTEXT("NotASection", "Actor '{0}' is not a mesh terrain section."), FText::FromString(SectionActor->GetName())),
					Context
				);
				continue;
			}

			if (Textures->IsEmpty())
			{
				PCGLog::LogWarningOnGraph(
					FText::Format(LOCTEXT("NoMaterialCache", "Section '{0}' has no material cache textures. Material cache may be disabled for this world."), FText::FromString(SectionActor->GetName())),
					Context
				);
				continue;
			}

			for (int32 TextureIndex = 0; TextureIndex < Textures->Num(); TextureIndex++)
			{
				if (UMaterialCacheVirtualTexture* Texture = (*Textures)[TextureIndex])
				{
					RequestPCGMaterialCacheResidency(Settings->Request, Region.UVRegion, SectionActor, Texture, TextureIndex, Context->Pins);
				}
			}
		}
	}

	if (!ArePCGMaterialCacheResidencyPinsComplete(Context->Pins))
	{
		Context->PauseUntilNextFrame();
		return false;
	}

	if (!Context->ResultData)
	{
		Context->ResultData = FPCGContext::NewObject_AnyThread<UPCGParamData>(Context);

		UPCGMetadata* Metadata = Context->ResultData->MutableMetadata();
		check(Metadata);

		FPCGMetadataAttribute<FString>* SectionAttr  = Metadata->CreateAttribute<FString>(GPCGMaterialCacheResidencySectionAttribute, FString(), /*bAllowInterpolation=*/false, /*bOverrideParent=*/false);
		FPCGMetadataAttribute<int32>*   TextureAttr  = Metadata->CreateAttribute<int32>(GPCGMaterialCacheResidencyTextureIndexAttribute, 0, false, false);
		FPCGMetadataAttribute<FString>* StatusAttr   = Metadata->CreateAttribute<FString>(GPCGMaterialCacheResidencyStatusAttribute, FString(), false, false);
		FPCGMetadataAttribute<int32>*   TileAttr     = Metadata->CreateAttribute<int32>(GPCGMaterialCacheResidencyTileCountAttribute, 0, false, false);
		FPCGMetadataAttribute<int32>*   ResidentAttr = Metadata->CreateAttribute<int32>(GPCGMaterialCacheResidencyResidentTileCountAttribute, 0, false, false);
		FPCGMetadataAttribute<int32>*   LevelAttr    = Metadata->CreateAttribute<int32>(GPCGMaterialCacheResidencyFinestResidentLevelAttribute, INDEX_NONE, false, false);

		if (!SectionAttr || !TextureAttr || !StatusAttr || !TileAttr || !ResidentAttr || !LevelAttr)
		{
			PCGE_LOG(Error, GraphAndLog, LOCTEXT("AttributeCreationFailed", "Failed to create residency result attributes."));
			return true;
		}

		const int32 RequestCount = Context->Pins.Num();
		int32 FailureCount = 0;

		for (const FPCGMaterialCacheResidencyPin& Pin : Context->Pins)
		{
			const EMaterialCacheResidencyStatus Status = Pin.Handle.GetStatus();
			const FMaterialCacheResidencyResult Result = Pin.Handle.GetResult();

			const PCGMetadataEntryKey Entry = Metadata->AddEntry();
			SectionAttr->SetValue(Entry, Pin.SectionName);
			TextureAttr->SetValue(Entry, Pin.TextureIndex);
			StatusAttr->SetValue(Entry, FString(MaterialCacheResidencyStatusToString(Status)));
			TileAttr->SetValue(Entry, Result.TileCount);
			ResidentAttr->SetValue(Entry, Result.ResidentTileCount);
			LevelAttr->SetValue(Entry, Result.FinestResidentLevel);

			if (!IsPCGMaterialCacheResidencySuccess(Settings->Request.Mode, Status))
			{
				FailureCount++;
				LogPCGMaterialCacheResidencyFailure(Context, Pin, Settings->Request.bFailIfNotResident);
			}
		}

		HandOverPCGMaterialCacheResidencyPins(Context, Settings->Request.Mode, MoveTemp(Context->Pins));

		UE_LOGF(LogPCG, Verbose, "MaterialCacheResidency: %d request(s), %d failure(s).", RequestCount, FailureCount);
	}

	for (const FPCGTaggedData& Input : Inputs)
	{
		FPCGTaggedData& Output = Context->OutputData.TaggedData.Add_GetRef(Input);
		Output.Pin = PCGPinConstants::DefaultOutputLabel;
	}

	FPCGTaggedData& ResultOutput = Context->OutputData.TaggedData.Emplace_GetRef();
	ResultOutput.Pin = PCGMaterialCacheResidencyConstants::ResultLabel;
	ResultOutput.Data = Context->ResultData;

	return true;
}

int32 UE::MeshPartition::ResolvePCGMaterialCacheMipLevel(const FPCGMaterialCacheResolution& Resolution, const UMaterialCacheVirtualTexture* Texture)
{
	switch (Resolution.Mode)
	{
	case EPCGMaterialCacheResolutionMode::MipLevel:
		return Resolution.MipLevel;
	default:
		return Texture ? Texture->GetMipLevelForWorldTexelSize(Resolution.WorldTexelSize) : 0;
	}
}

FBox2f UE::MeshPartition::MakePCGMaterialCacheResidencyRegion(const FVector2D& UVMin, const FVector2D& UVMax)
{
	return FBox2f(FVector2f(FVector2D::Min(UVMin, UVMax)), FVector2f(FVector2D::Max(UVMin, UVMax)));
}

void UE::MeshPartition::RequestPCGMaterialCacheResidency(
	const FPCGMaterialCacheResidencyRequest& Request,
	const FBox2f& UVRegion,
	const AActor* SectionActor,
	UMaterialCacheVirtualTexture* Texture,
	int32 TextureIndex,
	TArray<FPCGMaterialCacheResidencyPin>& OutPins
)
{
	const int32 MipLevel = ResolvePCGMaterialCacheMipLevel(Request.Resolution, Texture);

	FMaterialCacheResidencyParams Params;
	Params.Mode                  = Request.Mode;
	Params.UVRegion              = UVRegion;
	Params.MipLevel              = MipLevel;
	Params.AcquireTimeoutSeconds = Request.AcquireTimeoutSeconds > 0.0f ? FMath::Min(Request.AcquireTimeoutSeconds, GPCGMaterialCacheResidencyMaxTimeoutSeconds) : GPCGMaterialCacheResidencyMaxTimeoutSeconds;

	FPCGMaterialCacheResidencyPin& Pin = OutPins.Emplace_GetRef();
	Pin.Handle       = Texture->RequestResidency(Params);
	Pin.SectionName  = SectionActor->GetName();
	Pin.TextureIndex = TextureIndex;
}

bool UE::MeshPartition::ArePCGMaterialCacheResidencyPinsComplete(const TArray<FPCGMaterialCacheResidencyPin>& Pins)
{
	for (const FPCGMaterialCacheResidencyPin& Pin : Pins)
	{
		if (!Pin.Handle.IsComplete())
		{
			return false;
		}
	}

	return true;
}

bool UE::MeshPartition::IsPCGMaterialCacheResidencySuccess(EMaterialCacheResidencyMode Mode, EMaterialCacheResidencyStatus Status)
{
	switch (Mode)
	{
	case EMaterialCacheResidencyMode::Query:
		return Status == EMaterialCacheResidencyStatus::Completed;
	default:
		return Status == EMaterialCacheResidencyStatus::Resident;
	}
}

void UE::MeshPartition::LogPCGMaterialCacheResidencyFailure(FPCGContext* Context, const FPCGMaterialCacheResidencyPin& Pin, bool bFailIfNotResident)
{
	const FMaterialCacheResidencyResult Result = Pin.Handle.GetResult();

	const FText Message = FText::Format(
		LOCTEXT("RequestFailed", "Section '{0}' texture {1}: {2} ({3}/{4} tiles resident, finest resident level {5})."),
		FText::FromString(Pin.SectionName),
		Pin.TextureIndex,
		FText::FromString(MaterialCacheResidencyStatusToString(Pin.Handle.GetStatus())),
		Result.ResidentTileCount,
		Result.TileCount,
		Result.FinestResidentLevel
	);

	if (bFailIfNotResident)
	{
		PCGLog::LogErrorOnGraph(Message, Context);
	}
	else
	{
		PCGLog::LogWarningOnGraph(Message, Context);
	}
}

void UE::MeshPartition::HandOverPCGMaterialCacheResidencyPins(FPCGContext* Context, EMaterialCacheResidencyMode Mode, TArray<FPCGMaterialCacheResidencyPin>&& Pins)
{
	if (Mode != EMaterialCacheResidencyMode::RequestAndPin || Pins.IsEmpty())
	{
		return;
	}

	// Until now aborts released the pins through the context
	IPCGGraphExecutionSource* ExecutionSource = Context->ExecutionSource.Get();
	FPCGManagedResourceContainerHelper ContainerHelper(ExecutionSource);
	if (!ContainerHelper.IsValid())
	{
		PCGLog::LogWarningOnGraph(LOCTEXT("NoManagedResourceContainer", "The execution source has no managed resource container to own the residency pins, they will be released as this node completes."), Context);
		return;
	}

	UPCGManagedMaterialCacheResidency* ManagedResidency = FPCGContext::NewObject_AnyThread<UPCGManagedMaterialCacheResidency>(Context, CastChecked<UObject>(ExecutionSource));
	ManagedResidency->SetPins(MoveTemp(Pins));
	ContainerHelper.AddManagedResource(ManagedResidency);
}

#undef LOCTEXT_NAMESPACE
