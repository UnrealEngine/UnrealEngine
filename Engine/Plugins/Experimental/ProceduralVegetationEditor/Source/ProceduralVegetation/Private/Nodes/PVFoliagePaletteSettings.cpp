// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.
 
#include "PVFoliagePaletteSettings.h"

#include "PCGCommon.h"
#include "PCGEdge.h"
#include "PCGNode.h"
#include "PCGPin.h"
#include "PVCommon.h"
#include "PVCustomVersion.h"

#include "Data/PCGStaticMeshResourceData.h"

#include "DataTypes/PVData.h"
#include "DataTypes/PVFoliageData.h"
#include "DataTypes/PVFoliagePaletteMeshData.h"

#include "Engine/SkeletalMesh.h"
#include "Engine/StaticMesh.h"

#include "Facades/PVFoliageFacade.h"

#include "GeometryCollection/ManagedArrayCollection.h"

#include "Helpers/PCGSettingsHelpers.h"
#include "Helpers/PVAnalyticsHelper.h"
#include "Helpers/PVDistributionHelper.h"

#define LOCTEXT_NAMESPACE "PVFoliagePaletteSettings"

namespace PVFoliagePalette
{
	static const TCHAR* DefaultEntryNamePrefix = TEXT("Foliage");

	// Labels PCG appends after ours in UPCGSettings::AllInputPinProperties. UpdatePins drops the later of two
	// pins sharing a label, so an entry named after one of these replaces the pin PCG meant to add: taking
	// "Execution Dependency" costs the node its dependency pin, and taking "In" makes
	// ApplyDeprecationBeforeUpdatePins read a modern graph as a pre-pin one and reroute edges out of it.
	static bool IsReservedPinLabel(FName InName)
	{
		return InName == PCGPinConstants::DefaultInputLabel
			|| InName == PCGPinConstants::DefaultExecutionDependencyLabel
			|| InName == PCGPinConstants::DefaultParamsLabel;
	}
}

#if WITH_EDITOR
FLinearColor UPVFoliagePaletteSettings::GetNodeTitleColor() const
{
	return PV::NodeColors::Foliage;
}

FText UPVFoliagePaletteSettings::GetCategoryOverride() const
{
	return PV::Categories::Foliage;
}


FText UPVFoliagePaletteSettings::GetDefaultNodeTitle() const 
{ 
	return LOCTEXT("NodeTitle", "Foliage Palette");
}
 
FText UPVFoliagePaletteSettings::GetNodeTooltipText() const
{
	return LOCTEXT("NodeTooltip",
		"Define which mesh assets are used as leaves/needles/etc., feeding the Foliage Distributor."
		"\n\n"
		"Holds the list of leaf, needle, flower, or fruit meshes for this plant. The Foliage Distributor consumes this palette to scatter instances on the grown plant."
	);
}
 
void UPVFoliagePaletteSettings::PostEditChangeChainProperty(FPropertyChangedChainEvent& PropertyChangedEvent)
{
	FProperty* MemberProperty = nullptr;
	int32 ChangedIndex = INDEX_NONE;

	if (PropertyChangedEvent.PropertyChain.GetActiveMemberNode())
	{
		MemberProperty = PropertyChangedEvent.PropertyChain.GetActiveMemberNode()->GetValue();
	}

	// Named before Super, which synchronously drives UPCGNode::UpdatePins. An unnamed entry gets no pin, so
	// naming it afterwards leaves the pin missing until some later edit happens to rebuild the pins.
	if (MemberProperty && MemberProperty->GetFName() == GET_MEMBER_NAME_CHECKED(UPVFoliagePaletteSettings, FoliageInfos))
	{
		// Covers add (the new entry has no name), duplicate (the copy shares the original's name) and a
		// rename that empties or collides. A rename to an already unique name resolves to itself.
		// Keyed by MemberProperty: a string key carries no container type, so it misses the typed map keys and
		// degrades to a warning plus a linear search.
		ChangedIndex = PropertyChangedEvent.GetArrayIndex(MemberProperty);

		if (FoliageInfos.IsValidIndex(ChangedIndex))
		{
			FPVFoliageInfo& ChangedInfo = FoliageInfos[ChangedIndex];
			ChangedInfo.Name = MakeUniqueEntryName(ChangedInfo.Name, ChangedIndex);
		}
		else
		{
			// A whole array edit, pasting over the array or resetting it, reports no element index, so any
			// entry can be carrying a name that collides.
			MakeEntryNamesUnique();
		}
	}

	Super::PostEditChangeChainProperty(PropertyChangedEvent);

	FProperty* Property = PropertyChangedEvent.Property;

	if (MemberProperty && Property)
	{
		if (MemberProperty->GetFName() == GET_MEMBER_NAME_CHECKED(UPVFoliagePaletteSettings, FoliageInfos))
		{
			// Only a mesh assignment is worth reporting. A container edit, adding or duplicating an entry,
			// also reaches here with a valid index but nobody picked a mesh.
			if (Property->GetFName() == GET_MEMBER_NAME_CHECKED(FPVFoliageInfo, Mesh)
				&& FoliageInfos.IsValidIndex(ChangedIndex)
				&& !FoliageInfos[ChangedIndex].Mesh.IsNull())
			{
				PV::Analytics::SendFoliageMeshChangeEvent(FoliageInfos[ChangedIndex].Mesh.ToString());
			}

			PRAGMA_DISABLE_DEPRECATION_WARNINGS
			// For backwards compatibility. Records None for a pin driven entry, which is harmless because
			// this mirror is never read back.
			FoliageMeshes.Empty();
 
			for (int i = 0; i < FoliageInfos.Num(); i++)
			{
				FoliageMeshes.Add(FoliageInfos[i].Mesh);
			}
			PRAGMA_ENABLE_DEPRECATION_WARNINGS
			
		}
	}
}

void UPVFoliagePaletteSettings::ApplyDeprecation(UPCGNode* InOutNode)
{
	Super::ApplyDeprecation(InOutNode);
	
	for (const auto& Connection : PinConnectionsToUpdate)
	{
		if (Connection.Node.IsValid() && Connection.TargetNode.IsValid() && Connection.TargetNode->GetInputPin(Connection.ToPinLabel))
		{
			Connection.Node->AddEdgeTo(Connection.FromPinLabel, Connection.TargetNode.Get(), Connection.ToPinLabel);
		}
	}
}

void UPVFoliagePaletteSettings::ApplyDeprecationBeforeUpdatePins(UPCGNode* InOutNode, TArray<TObjectPtr<UPCGPin>>& InputPins,
                                                                 TArray<TObjectPtr<UPCGPin>>& OutputPins)
{
	Super::ApplyDeprecationBeforeUpdatePins(InOutNode, InputPins, OutputPins);

	// Only the removed legacy input pin should trigger this reroute. Entry pins are labelled after their
	// entry, never "In", so a graph re-saved with an entry wired up does not look like an old asset.
	if (InputPins.Num() > 0 && OutputPins.Num() > 0 && InputPins[0]->Properties.Label == PCGPinConstants::DefaultInputLabel)
	{
		auto InputPin = InputPins[0];
		auto OutputPin = OutputPins[0];

		if (InputPin->Edges.Num() > 0 && OutputPin->Edges.Num() > 0)
		{
			auto InputEdge = InputPin->Edges[0];
			auto OutputEdge = OutputPin->Edges[0];
			
			{
				// Foliage palette connection to Foliage distributor

				FPinConnectionInfo ConnectionInfo;
				ConnectionInfo.Node = MakeWeakObjectPtr(InOutNode);
				ConnectionInfo.TargetNode = MakeWeakObjectPtr(OutputEdge->OutputPin->Node);
				ConnectionInfo.FromPinLabel = OutputEdge->GetInputPinLabel();
				ConnectionInfo.ToPinLabel = PV::Pins::FoliageDistributorFoliageInputLabel;

				PinConnectionsToUpdate.Add(ConnectionInfo);
			}

			{
				FPinConnectionInfo ConnectionInfo;
				
				// Foliage palette Input pin gets connection to distributor
				ConnectionInfo.TargetNode = MakeWeakObjectPtr(OutputEdge->OutputPin->Node);
				ConnectionInfo.Node = MakeWeakObjectPtr(InputEdge->InputPin->Node);
				ConnectionInfo.FromPinLabel = InputEdge->GetInputPinLabel();
				ConnectionInfo.ToPinLabel = OutputEdge->GetOutputPinLabel();
				
				PinConnectionsToUpdate.Add(ConnectionInfo);
			}
		}
	}
}
#endif

TArray<FPCGPinProperties> UPVFoliagePaletteSettings::InputPinProperties() const
{
	TArray<FPCGPinProperties> Properties;
	Properties.Reserve(FoliageInfos.Num());

	const UPCGNode* Node = Cast<UPCGNode>(GetOuter());

	for (const FPVFoliageInfo& FoliageInfo : FoliageInfos)
	{
		if (FoliageInfo.Name.IsNone())
		{
			continue;
		}

		FPCGPinProperties& Pin = Properties.Emplace_GetRef(
			FoliageInfo.Name,
			FPCGDataTypeIdentifier{ FPVDataTypeInfoFoliagePaletteMesh::AsId() },
			/*bInAllowMultipleConnections=*/false,
			/*bAllowMultipleData=*/false);

#if WITH_EDITOR
		Pin.Tooltip = LOCTEXT("EntryPinTooltip", "Optional generated mesh for this entry.\n\nWhile this pin is connected the entry's Mesh picker is ignored and the mesh arriving here is used instead.");
#endif

		// Hide a mask entry's pin only while nothing is wired to it. An invisible pin gets no editor pin, and
		// the runtime graph is rebuilt from those, so hiding a connected pin would drop its edge on copy/paste.
		// Without an owning node there is nothing to ask, so the pin stays visible: a visible pin never loses an edge.
		if (FoliageInfo.bUseAsMask && Node && !Node->IsInputPinConnected(FoliageInfo.Name))
		{
			Pin.bInvisiblePin = true;
		}
	}

	return Properties;
}

FName UPVFoliagePaletteSettings::MakeUniqueEntryName(FName InBaseName, int32 InIndexToIgnore) const
{
	const auto IsTaken = [this, InIndexToIgnore](FName InCandidate)
		{
			if (PVFoliagePalette::IsReservedPinLabel(InCandidate))
			{
				return true;
			}

			for (int32 Index = 0; Index < FoliageInfos.Num(); ++Index)
			{
				if (Index != InIndexToIgnore && FoliageInfos[Index].Name == InCandidate)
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

	// FName carries a trailing "_N" as a number, so clearing it strips a suffix an earlier pass added and a
	// rename onto a taken "Foliage_2" searches from "Foliage" instead of producing "Foliage_2_1".
	FName Candidate = InBaseName.IsNone() ? FName(PVFoliagePalette::DefaultEntryNamePrefix) : InBaseName;
	Candidate.SetNumber(NAME_NO_NUMBER_INTERNAL);

	// Reuses the lowest free suffix, so removing an entry and adding another does not leave a gap.
	for (int32 Suffix = 1; ; ++Suffix)
	{
		Candidate.SetNumber(NAME_EXTERNAL_TO_INTERNAL(Suffix));

		if (!IsTaken(Candidate))
		{
			return Candidate;
		}
	}
}

void UPVFoliagePaletteSettings::MakeEntryNamesUnique()
{
	for (int32 Index = 0; Index < FoliageInfos.Num(); ++Index)
	{
		FoliageInfos[Index].Name = MakeUniqueEntryName(FoliageInfos[Index].Name, Index);
	}
}

FPCGDataTypeIdentifier UPVFoliagePaletteSettings::GetOutputPinTypeIdentifier() const
{
	return FPCGDataTypeIdentifier{ FPVDataTypeInfoFoliage::AsId() };
}
 
FPCGElementPtr UPVFoliagePaletteSettings::CreateElement() const
{
	return MakeShared<FPVFoliageElement>();
}

void UPVFoliagePaletteSettings::PostLoad()
{
	Super::PostLoad();

#if WITH_EDITORONLY_DATA
	PRAGMA_DISABLE_DEPRECATION_WARNINGS
	if (UserDataVersion < FPVCustomVersion::PaletteDeprecationsVersionGated)
	{
		if (bOverrideFoliage)
		{
			if (FoliageInfos.Num() == 0)
			{
				for (int32 i = 0; i < FoliageMeshes.Num(); i++)
				{
					FPVFoliageInfo& FoliageInfo = FoliageInfos.AddDefaulted_GetRef();
					FoliageInfo.bUseAsMask = FoliageMeshes[i].IsNull();
					FoliageInfo.Mesh = FoliageMeshes[i];
				}
			}
		}
	}
	PRAGMA_ENABLE_DEPRECATION_WARNINGS
#endif

	// Entries authored before names existed have none, and an unnamed entry gets no pin. Duplicates are
	// repaired here too, as a backstop for any that reached disk.
	MakeEntryNamesUnique();
}

bool FPVFoliageElement::ExecuteInternal(FPCGContext* InContext) const
{
	TRACE_CPUPROFILER_EVENT_SCOPE(FPVFoliageElement::Execute);
 
	check(InContext);
 
	const UPVFoliagePaletteSettings* Settings = InContext->GetInputSettings<UPVFoliagePaletteSettings>();
	check(Settings);

	FManagedArrayCollection FoliageCollection;
 
	UPVFoliageData* OutManagedArrayCollectionData = FPCGContext::NewObject_AnyThread<UPVFoliageData>(InContext);
 
	PV::Facades::FFoliageFacade Facade(FoliageCollection);
 
	TArray<FPVFoliageInfo> ResolvedFoliageInfos = Settings->FoliageInfos;

	for (FPVFoliageInfo& FoliageInfo : ResolvedFoliageInfos)
	{
		// Entries are matched to their pin by name rather than by position, so deleting or reordering other
		// entries cannot silently move a connection onto the wrong entry.
		const TArray<FPCGTaggedData> PinInputs = FoliageInfo.Name.IsNone()
			? TArray<FPCGTaggedData>()
			: InContext->InputData.GetInputsByPin(FoliageInfo.Name);

		bool bIsPinDriven = false;

		if (!PinInputs.IsEmpty())
		{
			const UPVFoliagePaletteMeshData* PinMeshData = Cast<UPVFoliagePaletteMeshData>(PinInputs[0].Data);

			if (!PinMeshData || PinMeshData->GetMeshPath().IsNull())
			{
				PCGLog::LogErrorOnGraph(
					FText::Format(
						LOCTEXT("InvalidPinFoliageMesh", "Foliage entry [{0}] is connected but received no mesh."),
						FText::FromName(FoliageInfo.Name)
					),
					InContext
				);
				return true;
			}

			if (FoliageInfo.bUseAsMask)
			{
				PCGLog::LogWarningOnGraph(
					FText::Format(
						LOCTEXT("MaskPinWithFoliageMesh", "Foliage entry [{0}] is a mask, so the mesh on its pin will be ignored."),
						FText::FromName(FoliageInfo.Name)
					),
					InContext
				);
			}
			else
			{
				FoliageInfo.Mesh = TSoftObjectPtr<UObject>(PinMeshData->GetMeshPath());
				FoliageInfo.bMeshTransient = PinMeshData->GetBakeState() == EPVFoliagePaletteMeshBakeState::Transient;
				bIsPinDriven = true;
			}
		}

		// A pin driven mesh can be transient, living in an unsaved package the asset registry does not know
		// about, so it is proved by loading below instead.
		if (!FoliageInfo.bUseAsMask && !bIsPinDriven && !PV::Utilities::DoesAssetExist(FoliageInfo.Mesh.ToSoftObjectPath()))
		{
			PCGLog::LogErrorOnGraph(
				FText::Format(
					LOCTEXT("NullFoliageMesh", "Foliage entry [{0}] has no mesh assigned, or its mesh doesn't exist."),
					FText::FromName(FoliageInfo.Name)
				),
				InContext
			);
			return true;
		}
		if (const UObject* MeshObject = FoliageInfo.Mesh.ToSoftObjectPath().TryLoad(nullptr, StaticCast<ELoadFlags>(LOAD_Quiet | LOAD_NoWarn)))
		{
			bool bHasZeroBounds = false;
			bool bHasNaniteAssemblies = false;
			if (const UStaticMesh* StaticMesh = Cast<UStaticMesh>(MeshObject))
			{
				FoliageInfo.NumLODs = StaticMesh->GetNumLODs();
				const FBoxSphereBounds Bounds = StaticMesh->GetBounds();
				bHasZeroBounds = Bounds.BoxExtent.IsZero() && Bounds.SphereRadius == 0;
#if WITH_EDITORONLY_DATA
				bHasNaniteAssemblies = !StaticMesh->GetNaniteSettings().NaniteAssemblyData.Nodes.IsEmpty();
#endif
			}
			if (const USkeletalMesh* SkeletalMesh = Cast<USkeletalMesh>(MeshObject))
			{
				FoliageInfo.NumLODs = SkeletalMesh->GetLODNum();
				const FBoxSphereBounds Bounds = SkeletalMesh->GetBounds();
				bHasZeroBounds = Bounds.BoxExtent.IsZero() && Bounds.SphereRadius == 0;
#if WITH_EDITORONLY_DATA
				bHasNaniteAssemblies = !SkeletalMesh->GetNaniteSettings().NaniteAssemblyData.Nodes.IsEmpty();
#endif
			}
			if (bHasZeroBounds)
			{
				PCGLog::LogErrorOnGraph(
					FText::Format(
						LOCTEXT("EmptyFoliageMesh", "A foliage mesh [{0}] has zero bounds. This is not supported."),
						FText::FromString(FoliageInfo.Mesh.GetAssetName())
					),
					InContext
				);
				return true;
			}
			if (bHasNaniteAssemblies)
			{
				PCGLog::LogErrorOnGraph(
					FText::Format(
						LOCTEXT("NaniteAssembliesFoliageMesh",
							"A foliage mesh [{0}] has Nanite Assemblies. Nanite Assembly foliage is not supported yet."),
						FText::FromString(FoliageInfo.Mesh.GetAssetName())
					),
					InContext
				);
				return true;
			}
		}
		else if (bIsPinDriven)
		{
			// Stands in for the DoesAssetExist gate skipped above, so an unresolvable path cannot reach the
			// facade unreported.
			PCGLog::LogErrorOnGraph(
				FText::Format(
					LOCTEXT("UnloadablePinFoliageMesh", "Foliage entry [{0}] received a mesh that could not be loaded."),
					FText::FromName(FoliageInfo.Name)
				),
				InContext
			);
			return true;
		}
	}

	Facade.SetFoliageInfos(ResolvedFoliageInfos);
 
	OutManagedArrayCollectionData->Initialize(MoveTemp(FoliageCollection));
	InContext->OutputData.TaggedData.Emplace(OutManagedArrayCollectionData);
 
	return true;
}
 
#undef LOCTEXT_NAMESPACE
