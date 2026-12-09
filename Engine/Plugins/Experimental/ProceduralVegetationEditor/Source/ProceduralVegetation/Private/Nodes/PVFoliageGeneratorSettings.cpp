// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "PVFoliageGeneratorSettings.h"

#include "PCGCommon.h"
#include "PCGContext.h"
#include "PCGPin.h"
#include "PVCommon.h"
#include "DataTypes/PVFoliagePaletteMeshData.h"
#include "DataTypes/PVMeshData.h"
#include "Facades/PVPlantFacade.h"
#include "Helpers/PCGHelpers.h"
#include "UObject/SoftObjectPath.h"
#include "Utils/PCGLogErrors.h"

#if WITH_EDITOR
#include "Implementations/PVFoliageGenerator.h"
#include "PCGGraphExecutionStateInterface.h"
#endif

#define LOCTEXT_NAMESPACE "PVFoliageGeneratorSettings"

static const TCHAR* DefaultEntryNamePrefix = TEXT("Foliage");

static bool IsReservedPinLabel(FName InName)
{
	return InName == PCGPinConstants::DefaultInputLabel
		|| InName == PCGPinConstants::DefaultExecutionDependencyLabel
		|| InName == PCGPinConstants::DefaultParamsLabel;
}

// The suffix also keeps the output side clear of PCG's "Out", so only input labels need reserving.
static FName MakeOutputPinLabel(FName InEntryName)
{
	return FName(*FString::Printf(TEXT("%s Mesh"), *InEntryName.ToString()));
}

#if WITH_EDITOR
static FString GetExecutionSourcePath(const FPCGContext* InContext)
{
	IPCGGraphExecutionSource* ExecutionSource = InContext->ExecutionSource.Get();
	if (!ExecutionSource)
	{
		return FString();
	}

	IPCGGraphExecutionSource* OriginalSource = ExecutionSource->GetExecutionState().GetOriginalSource();
	const UObject* SourceObject = Cast<UObject>(OriginalSource ? OriginalSource : ExecutionSource);

	return SourceObject ? SourceObject->GetPathName() : FString();
}
#endif

UPVFoliageGeneratorSettings::UPVFoliageGeneratorSettings()
{
	if (PCGHelpers::IsNewObjectAndNotDefault(this))
	{
		Entries.Emplace();
		Entries[0].Name = MakeUniqueEntryName(NAME_None, 0);
	}
}

#if WITH_EDITOR
FLinearColor UPVFoliageGeneratorSettings::GetNodeTitleColor() const
{
	return PV::NodeColors::Foliage;
}

FText UPVFoliageGeneratorSettings::GetCategoryOverride() const
{
	return PV::Categories::Foliage;
}

FText UPVFoliageGeneratorSettings::GetDefaultNodeTitle() const
{
	return LOCTEXT("NodeTitle", "Foliage Generator - Dev");
}

FText UPVFoliageGeneratorSettings::GetNodeTooltipText() const
{
	return LOCTEXT("NodeTooltip",
		"Turn a grown plant into a mesh that another plant can use as foliage."
		"\n\n"
		"Takes a meshed plant from a Mesh Builder or Foliage Distributor and produces a single mesh holding that plant's branches together with the foliage placed on them. Connect an entry's output to a Foliage Palette entry to grow that entry's mesh instead of picking an authored asset. Add an entry for each mesh this node should produce."
	);
}

void UPVFoliageGeneratorSettings::PostEditChangeChainProperty(FPropertyChangedChainEvent& PropertyChangedEvent)
{
	FProperty* MemberProperty = nullptr;

	if (PropertyChangedEvent.PropertyChain.GetActiveMemberNode())
	{
		MemberProperty = PropertyChangedEvent.PropertyChain.GetActiveMemberNode()->GetValue();
	}

	if (MemberProperty && MemberProperty->GetFName() == GET_MEMBER_NAME_CHECKED(UPVFoliageGeneratorSettings, Entries))
	{
		const int32 ChangedIndex = PropertyChangedEvent.GetArrayIndex(MemberProperty);

		if (Entries.IsValidIndex(ChangedIndex))
		{
			Entries[ChangedIndex].Name = MakeUniqueEntryName(Entries[ChangedIndex].Name, ChangedIndex);
		}
		else
		{
			MakeEntryNamesUnique();
		}
	}

	Super::PostEditChangeChainProperty(PropertyChangedEvent);
}
#endif

void UPVFoliageGeneratorSettings::PostLoad()
{
	Super::PostLoad();

	MakeEntryNamesUnique();
}

TArray<FPCGPinProperties> UPVFoliageGeneratorSettings::InputPinProperties() const
{
	TArray<FPCGPinProperties> Properties;
	Properties.Reserve(Entries.Num());

	for (const FPVFoliageGeneratorInfo& Entry : Entries)
	{
		FPCGPinProperties& Pin = Properties.Emplace_GetRef(
			Entry.Name,
			FPCGDataTypeIdentifier{ FPVDataTypeInfoMesh::AsId() },
			/*bInAllowMultipleConnections=*/false,
			/*bAllowMultipleData=*/false);

#if WITH_EDITOR
		Pin.Tooltip = LOCTEXT("EntryInputPinTooltip", "Plant this entry turns into a mesh.\n\nTakes the output of a Mesh Builder or a Foliage Distributor.");
#endif
	}

	return Properties;
}

TArray<FPCGPinProperties> UPVFoliageGeneratorSettings::OutputPinProperties() const
{
	TArray<FPCGPinProperties> Properties;
	Properties.Reserve(Entries.Num());

	for (const FPVFoliageGeneratorInfo& Entry : Entries)
	{
		FPCGPinProperties& Pin = Properties.Emplace_GetRef(
			MakeOutputPinLabel(Entry.Name),
			FPCGDataTypeIdentifier{ FPVDataTypeInfoFoliagePaletteMesh::AsId() },
			/*bInAllowMultipleConnections=*/true,
			/*bAllowMultipleData=*/false);

#if WITH_EDITOR
		Pin.Tooltip = LOCTEXT("EntryOutputPinTooltip", "Mesh this entry produced.\n\nConnect it to an entry on a Foliage Palette.");
#endif
	}

	return Properties;
}

FName UPVFoliageGeneratorSettings::MakeUniqueEntryName(FName InBaseName, int32 InIndexToIgnore) const
{
	const auto IsTaken = [this, InIndexToIgnore](FName InCandidate)
		{
			if (IsReservedPinLabel(InCandidate))
			{
				return true;
			}

			for (int32 Index = 0; Index < Entries.Num(); ++Index)
			{
				if (Index != InIndexToIgnore && Entries[Index].Name == InCandidate)
				{
					return true;
				}
			}

			return false;
		};

	if (!InBaseName.IsNone() && !IsTaken(InBaseName))
	{
		return InBaseName;
	}

	// FName holds a trailing "_N" as a number, so clearing it stops a rename onto a taken
	// "GeneratedFoliage_2" from producing "GeneratedFoliage_2_1".
	FName Candidate = InBaseName.IsNone() ? FName(DefaultEntryNamePrefix) : InBaseName;
	Candidate.SetNumber(NAME_NO_NUMBER_INTERNAL);

	if (!IsTaken(Candidate))
	{
		return Candidate;
	}

	for (int32 Suffix = 1; ; ++Suffix)
	{
		Candidate.SetNumber(NAME_EXTERNAL_TO_INTERNAL(Suffix));

		if (!IsTaken(Candidate))
		{
			return Candidate;
		}
	}
}

void UPVFoliageGeneratorSettings::MakeEntryNamesUnique()
{
	for (int32 Index = 0; Index < Entries.Num(); ++Index)
	{
		Entries[Index].Name = MakeUniqueEntryName(Entries[Index].Name, Index);
	}
}

FPCGElementPtr UPVFoliageGeneratorSettings::CreateElement() const
{
	return MakeShared<FPVFoliageGeneratorElement>();
}

bool FPVFoliageGeneratorElement::ExecuteInternal(FPCGContext* InContext) const
{
	TRACE_CPUPROFILER_EVENT_SCOPE(FPVFoliageGeneratorElement::Execute);

	check(InContext);

	const UPVFoliageGeneratorSettings* Settings = InContext->GetInputSettings<UPVFoliageGeneratorSettings>();
	check(Settings);

	// Every generation writes to one mesh path per entry, so this hash is all that tells them apart
	// downstream: a constant here leaves the Foliage Palette serving cached results for replaced geometry.
	uint32 ParamsHash = 0;

	if (InContext->DependenciesCrc.IsValid())
	{
		ParamsHash = InContext->DependenciesCrc.GetValue();
	}
	else
	{
		// The executor only fills DependenciesCrc in when the graph cache is on.
		FPCGCrc LocalCrc;
		GetDependenciesCrc(FPCGGetDependenciesCrcParams(&InContext->InputData, Settings, InContext->ExecutionSource.Get()), LocalCrc);

		ParamsHash = LocalCrc.IsValid() ? LocalCrc.GetValue() : 0;
	}

#if WITH_EDITOR
	// Overrides execute against a duplicated settings object, whose path would name a fresh package every run.
	const UPVFoliageGeneratorSettings* OriginalSettings = InContext->GetOriginalSettings<UPVFoliageGeneratorSettings>();
	check(OriginalSettings);

	const FString NodePath = OriginalSettings->GetPathName();
	const FString ExecutionSourcePath = GetExecutionSourcePath(InContext);
#endif

	for (int32 EntryIndex = 0; EntryIndex < Settings->Entries.Num(); ++EntryIndex)
	{
		const FPVFoliageGeneratorInfo& Entry = Settings->Entries[EntryIndex];

		const TArray<FPCGTaggedData> Inputs = InContext->InputData.GetInputsByPin(Entry.Name);
		if (Inputs.IsEmpty())
		{
			continue;
		}

		const UPVMeshData* MeshData = Cast<UPVMeshData>(Inputs[0].Data);
		if (!MeshData)
		{
			PCGLog::InputOutput::LogInvalidInputDataError(InContext);
			continue;
		}

		// A collection carrying no plant numbers is one plant as far as the merge is concerned.
		const PV::Facades::FPlantFacade PlantFacade(MeshData->GetCollection());
		const int32 NumPlants = PlantFacade.IsValid() ? PlantFacade.GetPlantNumbers().Num() : 1;

		if (NumPlants > 1)
		{
			PCGLog::LogWarningOnGraph(
				FText::Format(
					LOCTEXT("MultiPlantInput", "Entry {0} carries {1} plants. Each entry produces one mesh, so all of them are merged into it."),
					FText::FromName(Entry.Name),
					FText::AsNumber(NumPlants)
				),
				InContext);
		}

		FSoftObjectPath MeshPath;

#if WITH_EDITOR
		const FString PackageName = FPVFoliageGenerator::MakeMeshPackageName(NodePath, ExecutionSourcePath, EntryIndex);
		MeshPath = FPVFoliageGenerator::GenerateMesh(MeshData->GetCollection(), MeshData->GetLODs(), PackageName);
#endif

		UPVFoliagePaletteMeshData* OutMeshData = FPCGContext::NewObject_AnyThread<UPVFoliagePaletteMeshData>(InContext);

		// An empty path leaves the Foliage Palette reporting the entry as unfed.
		OutMeshData->Initialize(MeshPath, Settings->MeshBakeState, ParamsHash);

		FPCGTaggedData& Output = InContext->OutputData.TaggedData.Emplace_GetRef();
		Output.Data = OutMeshData;
		Output.Pin = MakeOutputPinLabel(Entry.Name);
	}

	return true;
}

#undef LOCTEXT_NAMESPACE
