// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "PVLODTierSplitterSettings.h"

#include "ProceduralVegetationModule.h"
#include "PVCommon.h"

#include "DataTypes/PVMeshData.h"

#include "Facades/PVAttributesNames.h"

#include "GeometryCollection/ManagedArrayCollection.h"

#include "Helpers/PCGHelpers.h"

#include "Implementations/PVBoneBuilder.h"

#include "ProfilingDebugging/CpuProfilerTrace.h"

#include "Utils/PCGLogErrors.h"

#define LOCTEXT_NAMESPACE "PVLODTierSplitterSettings"

namespace PVLODTierSplitter
{
	static TArray<FName> MakeTierPinLabels(const TArray<FPVLODTier>& InTiers, const int32 InNumLabels)
	{
		TArray<FName> Labels;
		Labels.Reserve(InNumLabels);

		TSet<FName> TakenLabels;
		TakenLabels.Reserve(InNumLabels);

		for (int32 TierIndex = 0; TierIndex < InNumLabels; ++TierIndex)
		{
			const FName TierName = InTiers[TierIndex].TierName;
			const FString BaseLabel = TierName.IsNone()
				? PV::Pins::MakeTierPinLabel(TierIndex).ToString()
				: TierName.ToString();

			FName Label(*BaseLabel);
			for (int32 Suffix = 2; TakenLabels.Contains(Label); ++Suffix)
			{
				Label = FName(*FString::Printf(TEXT("%ls %i"), *BaseLabel, Suffix));
			}

			TakenLabels.Emplace(Label);
			Labels.Emplace(Label);
		}

		return Labels;
	}
}

#if WITH_EDITORONLY_DATA
namespace PVLODTierSplitter
{
	static FText DescribeSelection(const FPVLODTier& InTier)
	{
		if (InTier.SelectionMode == EPVLODTierSelectionMode::Explicit)
		{
			if (InTier.LODIndices.IsEmpty())
			{
				return LOCTEXT("SelectionNothingListed", "nothing, no LOD indices are listed");
			}

			const FString Indices = FString::JoinBy(InTier.LODIndices, TEXT(", "),
				[](const int32 InIndex)
				{
					return FString::FromInt(InIndex);
				});

			return FText::Format(LOCTEXT("SelectionExplicit", "source LODs {0}, in ascending order"), FText::FromString(Indices));
		}

		const int32 FirstLOD = FMath::Max(InTier.FirstLOD, 0);

		if (InTier.bIncludeAllRemainingLODs)
		{
			return FText::Format(LOCTEXT("SelectionOpenRange", "source LOD {0} and every LOD after it"), FirstLOD);
		}

		if (InTier.LastLOD < FirstLOD)
		{
			return LOCTEXT("SelectionEmptyRange", "nothing, Last LOD is before First LOD");
		}

		if (InTier.LastLOD == FirstLOD)
		{
			return FText::Format(LOCTEXT("SelectionSingleLOD", "source LOD {0} alone"), FirstLOD);
		}

		return FText::Format(LOCTEXT("SelectionRange", "source LODs {0} to {1}"), FirstLOD, InTier.LastLOD);
	}

	static FText MakePinTooltip(const FPVLODTier& InTier)
	{
		return FText::Format(LOCTEXT("PinTooltipEnabled",
			"'{0}': {1}, re-indexed from 0.\n\nA self-sufficient mesh carrying its own skeleton and bones, so this pin feeds "
			"one Export node and one asset."),
			FText::FromName(InTier.TierName), DescribeSelection(InTier));
	}
}
#endif // WITH_EDITORONLY_DATA

UPVLODTierSplitterSettings::UPVLODTierSplitterSettings()
{
	if (PCGHelpers::IsNewObjectAndNotDefault(this))
	{
		FPVLODTier& DefaultTier = Tiers.Emplace_GetRef();
		DefaultTier.bIncludeAllRemainingLODs = true;
	}
}

#if WITH_EDITOR
FLinearColor UPVLODTierSplitterSettings::GetNodeTitleColor() const
{
	return PV::NodeColors::Mesh;
}

FText UPVLODTierSplitterSettings::GetCategoryOverride() const
{
	return PV::Categories::Mesh;
}

FText UPVLODTierSplitterSettings::GetDefaultNodeTitle() const
{
	return LOCTEXT("NodeTitle", "LOD Tier Splitter");
}

FText UPVLODTierSplitterSettings::GetNodeTooltipText() const
{
	return LOCTEXT("NodeTooltip",
		"Split one LOD chain into a separate mesh per platform tier, one output pin each."
		"\n\n"
		"Each tier takes the subset of the incoming LODs it cares about and gets it re-indexed from 0, so a Nanite tier of "
		"the highest LOD alone, a Desktop tier of LOD 0-3 and a Mobile tier starting at LOD 1 each look like an ordinary "
		"chain to whatever they feed. Wire every tier to its own Export node to get one asset per tier."
	);
}

EPCGChangeType UPVLODTierSplitterSettings::GetChangeTypeForProperty(FPropertyChangedEvent& PropertyChangedEvent) const
{
	EPCGChangeType ChangeType = Super::GetChangeTypeForProperty(PropertyChangedEvent);

	if (PropertyChangedEvent.GetMemberPropertyName() == GET_MEMBER_NAME_CHECKED(UPVLODTierSplitterSettings, Tiers))
	{
		const FName LeafPropertyName = PropertyChangedEvent.GetPropertyName();
		if (LeafPropertyName == GET_MEMBER_NAME_CHECKED(UPVLODTierSplitterSettings, Tiers)
			|| LeafPropertyName == GET_MEMBER_NAME_CHECKED(FPVLODTier, TierName))
		{
			ChangeType |= EPCGChangeType::Structural;
		}
	}

	return ChangeType;
}

#endif

int32 UPVLODTierSplitterSettings::NumTiersWithPins() const
{
	return FMath::Min(Tiers.Num(), PV::Pins::MaxTierPins);
}

TArray<FPCGPinProperties> UPVLODTierSplitterSettings::OutputPinProperties() const
{
	const int32 NumPinnedTiers = NumTiersWithPins();

	TArray<FPCGPinProperties> Properties;
	Properties.Reserve(NumPinnedTiers);

	const FPCGDataTypeIdentifier OutputType = GetOutputPinTypeIdentifier();
	const TArray<FName> PinLabels = PVLODTierSplitter::MakeTierPinLabels(Tiers, NumPinnedTiers);

	for (int32 TierIndex = 0; TierIndex < NumPinnedTiers; ++TierIndex)
	{
		FPCGPinProperties& Pin = Properties.Emplace_GetRef(PinLabels[TierIndex], OutputType);

		Pin.SetAllowMultipleConnections(true);
		Pin.bAllowMultipleData = false;
#if WITH_EDITORONLY_DATA
		Pin.Tooltip = PVLODTierSplitter::MakePinTooltip(Tiers[TierIndex]);
#endif
	}

	return Properties;
}

FPCGDataTypeIdentifier UPVLODTierSplitterSettings::GetInputPinTypeIdentifier() const
{
	return FPCGDataTypeIdentifier{ FPVDataTypeInfoMesh::AsId() };
}

FPCGDataTypeIdentifier UPVLODTierSplitterSettings::GetOutputPinTypeIdentifier() const
{
	return FPCGDataTypeIdentifier{ FPVDataTypeInfoMesh::AsId() };
}

FPCGElementPtr UPVLODTierSplitterSettings::CreateElement() const
{
	return MakeShared<FPVLODTierSplitterElement>();
}

bool FPVLODTierSplitterElement::ExecuteInternal(FPCGContext* InContext) const
{
	TRACE_CPUPROFILER_EVENT_SCOPE(FPVLODTierSplitterElement::ExecuteInternal);

	check(InContext);

	const UPVLODTierSplitterSettings* Settings = InContext->GetInputSettings<UPVLODTierSplitterSettings>();
	check(Settings);

	const TArray<FPCGTaggedData>& Inputs = InContext->InputData.GetInputsByPin(PCGPinConstants::DefaultInputLabel);
	const UPVMeshData* InputData = Inputs.IsEmpty() ? nullptr : Cast<UPVMeshData>(Inputs[0].Data);
	if (!InputData)
	{
		PCGLog::InputOutput::LogInvalidInputDataError(InContext);
		return true;
	}

	const int32 NumSourceLODs = InputData->NumLODs();
	if (NumSourceLODs == 0)
	{
		PCGLog::LogErrorOnGraph(LOCTEXT("NoSourceLODs",
			"The incoming mesh carries no LODs, so there is nothing to split. Put a Mesh Builder upstream."), InContext);
		return true;
	}

	const int32 NumPinnedTiers = Settings->NumTiersWithPins();
	if (NumPinnedTiers == 0)
	{
		PCGLog::LogErrorOnGraph(LOCTEXT("NoTiers", "Configure at least one tier to split the incoming LOD chain into."), InContext);
		return true;
	}

	if (Settings->Tiers.Num() > NumPinnedTiers)
	{
		PCGLog::LogWarningOnGraph(FText::Format(LOCTEXT("SurplusTiersIgnored",
			"{0} tiers are configured but only the first {1} have an output pin. The rest are ignored."),
			Settings->Tiers.Num(), NumPinnedTiers), InContext);
	}

	const bool bIncomingHasBones = InputData->GetCollection().NumElements(PV::GroupNames::BonesGroup) > 0;

	FPVResolvedLODTier Resolved;

	const TArray<FName> PinLabels = PVLODTierSplitter::MakeTierPinLabels(Settings->Tiers, NumPinnedTiers);

	for (int32 TierIndex = 0; TierIndex < NumPinnedTiers; ++TierIndex)
	{
		const FPVLODTier& Tier = Settings->Tiers[TierIndex];

		TRACE_CPUPROFILER_EVENT_SCOPE(FPVLODTierSplitterElement::EmitTier);

		PV::LOD::ResolveTier(Tier, NumSourceLODs, Resolved);

		if (!Resolved.IssueReports.IsEmpty())
		{
			TArray<FText> Diagnostics;
			Diagnostics.Reserve(Resolved.IssueReports.Num());
			for (const FPVLODTierIssueReport& Report : Resolved.IssueReports)
			{
				Diagnostics.Emplace(Report.Text);
			}

			PCGLog::LogWarningOnGraph(FText::Join(FText::FromString(TEXT(" ")), Diagnostics), InContext);
		}

		const FText TierName = FText::FromName(Tier.TierName);
		const FName PinLabel = PinLabels[TierIndex];

		if (!Resolved.ShouldEmit())
		{
			PCGLog::LogErrorOnGraph(FText::Format(LOCTEXT("TierSelectedNothing",
				"Tier '{0}' selects none of the incoming chain's {1} LODs, so pin '{2}' carries nothing."),
				TierName, NumSourceLODs, FText::FromName(PinLabel)), InContext);
			continue;
		}

		UPVMeshData* TierData = FPCGContext::NewObject_AnyThread<UPVMeshData>(InContext);

		TierData->ReserveLODs(Resolved.SourceLODIndices.Num());
		for (const int32 SourceLODIndex : Resolved.SourceLODIndices)
		{
			TierData->AddLODCopy(InputData->GetLOD(SourceLODIndex));
		}

		for (const TObjectPtr<const UObject>& ManagedResource : InputData->GetManagedResources())
		{
			TierData->AddManagedResource(ManagedResource);
		}

		const bool bReusedBones = Tier.bReuseIncomingBones && bIncomingHasBones && Resolved.SourceLODIndices[0] == 0;
		if (bReusedBones)
		{
			FManagedArrayCollection TierSkeleton;
			InputData->GetCollection().CopyTo(&TierSkeleton);
			TierData->Initialize(MoveTemp(TierSkeleton));
		}
		else if (!FPVBoneBuilder::BuildAndSkin(*TierData, Tier.BoneParams))
		{
			if (TierData->GetCollection().NumElements(PV::GroupNames::PointGroup) == 0)
			{
				FManagedArrayCollection FallbackSkeleton;
				InputData->GetCollection().CopyTo(&FallbackSkeleton);
				TierData->Initialize(MoveTemp(FallbackSkeleton));

				if (FPVBoneBuilder::CreateBones(TierData->GetCollection(), Tier.BoneParams))
				{
					FPVBoneBuilder::SkinLODs(TierData->GetCollection(), TierData->GetMutableLODs());
				}
			}

			PCGLog::LogWarningOnGraph(FText::Format(LOCTEXT("TierBonesFailed",
				"Tier '{0}' could not build a complete bone set of its own, and animates incorrectly if it is exported. "
				"See the log for why."),
				TierName), InContext);
		}

		UE_LOGF(LogProceduralVegetation, Verbose,
			"Tier '%ls' emitted %i LODs on '%ls' with %ls bones (source LOD %i became LOD 0).",
			*Tier.TierName.ToString(), Resolved.SourceLODIndices.Num(), *PinLabel.ToString(),
			bReusedBones ? TEXT("reused") : TEXT("rebuilt"), Resolved.SourceLODIndices[0]);

		FPCGTaggedData& Output = InContext->OutputData.TaggedData.Emplace_GetRef();
		Output.Data = TierData;
		Output.Pin = PinLabel;
	}

	if (InContext->OutputData.TaggedData.IsEmpty())
	{
		PCGLog::LogWarningOnGraph(LOCTEXT("NoTierEmitted",
			"No tier emitted a mesh, so every output pin carries nothing. Fix the tiers reported above."), InContext);
	}

	return true;
}

#undef LOCTEXT_NAMESPACE
