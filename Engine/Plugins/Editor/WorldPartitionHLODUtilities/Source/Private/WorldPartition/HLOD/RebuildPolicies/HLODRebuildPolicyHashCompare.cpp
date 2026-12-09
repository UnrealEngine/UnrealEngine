// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "WorldPartition/HLOD/RebuildPolicies/HLODRebuildPolicyHashCompare.h"
#include "WorldPartition/HLOD/HLODActor.h"
#include "WorldPartition/HLOD/HLODBuilder.h"
#include "WorldPartition/HLOD/HLODInstancedStaticMeshComponent.h"
#include "WorldPartition/HLOD/HLODLayer.h"
#include "WorldPartition/HLOD/HLODModifier.h"
#include "WorldPartition/HLOD/HLODSourceActors.h"

UHLODRebuildPolicyData* UHLODRebuildPolicyHashCompare::ComputeDataForRebuildPolicy(const AWorldPartitionHLOD* InHLODActor, const TArray<UActorComponent*>& InSourceComponents, const UHLODRebuildPolicyData* InExistingPolicyData) const
{
	TRACE_CPUPROFILER_EVENT_SCOPE(UHLODRebuildPolicyHashCompare::ComputeDataForRebuildPolicy);

	FHLODHashBuilder HashBuilder;
	ComputeHLODHash(HashBuilder, InHLODActor, InSourceComponents);

	UHLODRebuildPolicyHashData* HashData = NewObject<UHLODRebuildPolicyHashData>();
	HashData->HLODHash = HashBuilder.GetCrc();
	HashData->HLODHashReport = HashBuilder.BuildHashReport();

	return HashData;
}

EHLODRebuildPolicyDecision UHLODRebuildPolicyHashCompare::Evaluate(const AWorldPartitionHLOD* InHLODActor, const UHLODRebuildPolicyData* InOldData, const UHLODRebuildPolicyData* InNewData, FString& OutReason) const
{
	TRACE_CPUPROFILER_EVENT_SCOPE(UHLODRebuildPolicyHashCompare::Evaluate);

	const UHLODRebuildPolicyHashData* OldData = Cast<UHLODRebuildPolicyHashData>(InOldData);
	const UHLODRebuildPolicyHashData* NewData = CastChecked<UHLODRebuildPolicyHashData>(InNewData);

	// Hash used to be stored directly in the HLOD actor, so retrieve it from there when necessary
PRAGMA_DISABLE_DEPRECATION_WARNINGS
	const uint32 OldHash = OldData ? OldData->HLODHash : InHLODActor->GetHLODHash();
PRAGMA_ENABLE_DEPRECATION_WARNINGS
	const uint32 NewHash = NewData->HLODHash;

	if (OldHash == NewHash)
	{
		return EHLODRebuildPolicyDecision::RejectRebuild;
	}

	// Report the differing hash entries. The old report is read from the HLOD actor build report, as the policy data doesn't save its own copy.
	const FString OldReport(OldData ? InHLODActor->GetHLODBuildReportDetails() : FStringView());
	if (OldReport.IsEmpty())
	{
		const FHLODRebuildPolicyDataSet& StoredDataSet = InHLODActor->GetHLODRebuildPolicyDataSet();
		int32 NumNullEntries = 0;
		for (const TObjectPtr<UHLODRebuildPolicyData>& Entry : StoredDataSet)
		{
			NumNullEntries += Entry ? 0 : 1;
		}
		OutReason = FString::Printf(TEXT("%ls (stored data set: %d entries, %d null; old hash: %08X, new hash: %08X)"),
			OldData ? TEXT("stored hash data has an empty report") : TEXT("no stored hash data for this policy"),
			StoredDataSet.Num(), NumNullEntries, OldHash, NewHash);
	}
	else
	{
		const FString& NewReport = NewData->HLODHashReport;

		TArray<FString> OldLines;
		TArray<FString> NewLines;
		OldReport.ParseIntoArrayLines(OldLines);
		NewReport.ParseIntoArrayLines(NewLines);
		const TSet<FString> OldSet(OldLines);
		const TSet<FString> NewSet(NewLines);

		static constexpr int32 MaxReportedDiffs = 8;
		int32 NumDiffs = 0;
		TStringBuilder<1024> Diff;
		for (const FString& Line : NewLines)
		{
			if (!OldSet.Contains(Line) && NumDiffs++ < MaxReportedDiffs)
			{
				Diff.Appendf(TEXT("\n\t+ %s"), *Line);
			}
		}
		for (const FString& Line : OldLines)
		{
			if (!NewSet.Contains(Line) && NumDiffs++ < MaxReportedDiffs)
			{
				Diff.Appendf(TEXT("\n\t- %s"), *Line);
			}
		}

		OutReason = FString::Printf(TEXT("hash mismatch (old: %08X, new: %08X), %d entries differ%s"), OldHash, NewHash, NumDiffs, Diff.ToString());

		UE_LOGF(LogHLODBuilder, Verbose, "Old HLOD hash report for %ls:\n%ls", *InHLODActor->GetActorLabel(), *OldReport);
		UE_LOGF(LogHLODBuilder, Verbose, "New HLOD hash report for %ls:\n%ls", *InHLODActor->GetActorLabel(), *NewReport);
	}

	return EHLODRebuildPolicyDecision::ApproveRebuild;
}

void UHLODRebuildPolicyHashCompare::ComputeHLODHash(FHLODHashBuilder& InHashBuilder, const AWorldPartitionHLOD* InHLODActor, const TArray<UActorComponent*>& InSourceComponents) const
{
	// Base key, changing this will force a rebuild of all HLODs
	FString HLODBaseKey = TEXT("0D33837AB1A04CC2AEEB04C5C217DE96");
	InHashBuilder.HashField(HLODBaseKey, TEXT("HLODBaseKey"));

	// HLOD Source Actors
	if (ensure(InHLODActor->GetSourceActors()))
	{
		InHLODActor->GetSourceActors()->ComputeHLODHash(InHashBuilder);
	}

	// Let modifier contribute to hash
	if (const UWorldPartitionHLODSourceActors* HLODSourceActors = InHLODActor->GetSourceActors())
	{
		if (const UHLODLayer* HLODLayer = HLODSourceActors->GetHLODLayer())
		{
			if (const UClass* HLODModifierClass = HLODLayer->GetHLODModifierClass())
			{
				HLODModifierClass->GetDefaultObject<UWorldPartitionHLODModifier>()->ComputeHLODActorHash(InHashBuilder, InHLODActor);
			}
		}
	}

	// Min Visible Distance
	InHashBuilder.HashField(InHLODActor->GetMinVisibleDistance(), TEXT("MinVisibleDistance"));

	// ISM Component Class
	TSubclassOf<UHLODInstancedStaticMeshComponent> HLODISMComponentClass = UHLODBuilder::GetInstancedStaticMeshComponentClass();
	if (HLODISMComponentClass != UHLODInstancedStaticMeshComponent::StaticClass())
	{
		InHashBuilder.HashField(HLODISMComponentClass->GetPathName(), TEXT("HLODISMComponentClass"));
	}

	// Append all components hashes
	UHLODBuilder::ComputeHLODHash(InHashBuilder, InSourceComponents);
}
