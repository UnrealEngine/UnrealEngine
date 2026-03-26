// Copyright Epic Games, Inc. All Rights Reserved.

#include "Graph/DataOverride/PCGDataOverrideHelpers.h"

#include "PCGContext.h"
#include "Data/PCGPointArrayData.h"
#include "Graph/PCGSourceDataContainer.h"
#include "Graph/PCGStackContext.h"

namespace PCG::DataOverride
{
	namespace Helpers
	{
		FXxHash64 ComputeDataHash(const FPCGStack& InStack)
		{
			FXxHash64Builder HashBuilder;

			for (const FPCGStackFrame& Frame : InStack.GetStackFrames())
			{
				if (Frame.IsLoopIndexFrame())
				{
					const int32 LoopIndex = Frame.LoopIndex;
					HashBuilder.Update(&LoopIndex, sizeof(LoopIndex));
				}
				else
				{
					// Skip the execution source, since it is not relevant to the local data.
					const UObject* FrameObject = Frame.GetObject_NoGuard();
					if (!FrameObject || FrameObject->Implements<UPCGGraphExecutionSource>())
					{
						continue;
					}

					const FString Path = Frame.Object.ToString();
					HashBuilder.Update(*Path, Path.Len() * sizeof(TCHAR));
				}
			}

			const FXxHash64 Result = HashBuilder.Finalize();
			return Result;
		}

		FXxHash64 ComputeDataHashWithPin(const FPCGStack& InStack, const FName PinLabel)
		{
			const FXxHash64 PinlessKey = ComputeDataHash(InStack);
			return ComputeDataHashWithPin(PinlessKey, PinLabel);
		}

		FXxHash64 ComputeDataHashWithPin(const FXxHash64 NodeKey, const FName PinLabel)
		{
			if (PinLabel == NAME_None)
			{
				return NodeKey;
			}

			FXxHash64Builder HashBuilder;
			HashBuilder.Update(&NodeKey, sizeof(NodeKey));

			const FString PinString = PinLabel.ToString();
			HashBuilder.Update(*PinString, PinString.Len() * sizeof(TCHAR));

			return HashBuilder.Finalize();
		}
	} // namespace Helpers

	namespace Keys
	{
		FXxHash64 ComputePositionHash(const FVector& InLocation, const double Tolerance)
		{
			// 0 Tolerance is an exact spatial hash
			if (FMath::Max(Tolerance, 0.0) == 0.0)
			{
				return FXxHash64::HashBuffer(&InLocation, sizeof(InLocation));
			}

			// IMPLEMENTATION NOTE: A significant change in location or bounds will orphan this override.
			const int64 GridX = FMath::RoundToInt(InLocation.X / Tolerance);
			const int64 GridY = FMath::RoundToInt(InLocation.Y / Tolerance);
			const int64 GridZ = FMath::RoundToInt(InLocation.Z / Tolerance);

			const int64 Grid[] = {GridX, GridY, GridZ};
			return FXxHash64::HashBuffer(&Grid, sizeof(Grid));
		}

		FXxHash64 ComputeTransformHash(const FTransform& InTransform, const double Tolerance)
		{
			if (FMath::Max(Tolerance, 0.0) == 0.0)
			{
				return FXxHash64::HashBuffer(&InTransform, sizeof(InTransform));
			}

			const FVector Location = InTransform.GetLocation();
			const int64 GridX = FMath::RoundToInt(Location.X / Tolerance);
			const int64 GridY = FMath::RoundToInt(Location.Y / Tolerance);
			const int64 GridZ = FMath::RoundToInt(Location.Z / Tolerance);

			FXxHash64Builder HashBuilder;
			const int64 Grid[] = {GridX, GridY, GridZ};
			HashBuilder.Update(Grid, sizeof(Grid));

			// @todo_pcg: Scale doesn't follow the same spatial tolerance as location. Might experiment with a
			// separate tolerance or leave it directly hashed.
			const FQuat Rotation = InTransform.GetRotation();
			HashBuilder.Update(&Rotation, sizeof(Rotation));
			const FVector Scale = InTransform.GetScale3D();
			HashBuilder.Update(&Scale, sizeof(Scale));

			return HashBuilder.Finalize();
		}

		FXxHash64 ComputeAABBHash(const FBox& InBounds, const double Tolerance)
		{
			if (FMath::Max(Tolerance, 0.0) == 0.0)
			{
				return FXxHash64::HashBuffer(&InBounds, sizeof(InBounds));
			}

			const int64 Grid[] = {
				FMath::RoundToInt(InBounds.Min.X / Tolerance),
				FMath::RoundToInt(InBounds.Min.Y / Tolerance),
				FMath::RoundToInt(InBounds.Min.Z / Tolerance),
				FMath::RoundToInt(InBounds.Max.X / Tolerance),
				FMath::RoundToInt(InBounds.Max.Y / Tolerance),
				FMath::RoundToInt(InBounds.Max.Z / Tolerance)
			};

			return FXxHash64::HashBuffer(&Grid, sizeof(Grid));
		}
	} // namespace Keys

	bool HasNodeLevelDataOverrides(FPCGContext* Context)
	{
		const FPCGSourceDataContainer* DataContainer = Context ? Context->GetSourceDataContainer() : nullptr;
		const FPCGStack* Stack = DataContainer ? Context->GetStack() : nullptr;
		if (!DataContainer || !Stack || DataContainer->IsEmpty())
		{
			return false;
		}

		// @todo_pcg: Investigate the need to push the node to the stack
		// First check if the node has data override deltas.
		FPCGStack NodeStack = *Stack;
		NodeStack.PushFrame(Context->Node);
		const FXxHash64 NodeKey = Helpers::ComputeDataHash(NodeStack);
		const FPCGSourceDataStorageKey NodeStorageKey(Constants::DefaultOverrideLabel, NodeKey.Hash);
		return DataContainer->Get<FPCGDeltaCollection>(NodeStorageKey).IsValid();
	}

	bool HasPinLevelDataOverrides(FPCGContext* Context, const FPCGTaggedData& InTaggedData)
	{
		const FPCGSourceDataContainer* DataContainer = Context ? Context->GetSourceDataContainer() : nullptr;
		const FPCGStack* Stack = DataContainer ? Context->GetStack() : nullptr;
		if (!DataContainer || !Stack || DataContainer->IsEmpty())
		{
			return false;
		}

		FPCGStack NodeStack = *Stack;
		NodeStack.PushFrame(Context->Node);
		const FXxHash64 NodeKey = Helpers::ComputeDataHash(NodeStack);
		const FXxHash64 PinKey = Helpers::ComputeDataHashWithPin(NodeKey, InTaggedData.Pin);
		const FPCGSourceDataStorageKey PinStorageKey(Constants::DefaultOverrideLabel, PinKey.Hash);
		return DataContainer->Get<FPCGDeltaCollection>(PinStorageKey).IsValid();
	}

	bool HasAnyDataOverrides(FPCGContext* Context, const TArrayView<const FPCGTaggedData> InTaggedData)
	{
		if (HasNodeLevelDataOverrides(Context))
		{
			return true;
		}

		for (const FPCGTaggedData& TaggedData : InTaggedData)
		{
			if (HasPinLevelDataOverrides(Context, TaggedData))
			{
				return true;
			}
		}

		return false;
	}

	// @todo_pcg: Still requires collision handling. Will be done in future pass.
	void ApplyDataOverrides(FPCGContext* Context, const TArrayView<FPCGTaggedData> OutTaggedData)
	{
		const FPCGSourceDataContainer* DataContainer = Context ? Context->GetSourceDataContainer() : nullptr;
		if (!DataContainer)
		{
			return;
		}

		const FPCGStack* Stack = Context->GetStack();
		if (!Stack)
		{
			return;
		}

		FPCGStack NodeStack = *Stack;
		NodeStack.PushFrame(Context->Node);
		const FXxHash64 NodeKey = Helpers::ComputeDataHash(NodeStack);
		for (FPCGTaggedData& TaggedData : OutTaggedData)
		{
			// @todo_pcg: This should be part of a registry. For now, default to points, but should be element
			// We have data ownership at either phase and thus const_cast is okay.
			if (UPCGData* PCGData = const_cast<UPCGData*>(Cast<UPCGData>(TaggedData.Data)))
			{
				FPCGSourceDataStorageKey PinDataKey(Constants::DefaultOverrideLabel, Helpers::ComputeDataHashWithPin(NodeKey, TaggedData.Pin).Hash);

				// Check to see if the pin itself has overrides
				FConstSharedStruct SharedStruct = DataContainer->Get<FPCGDeltaCollection>(PinDataKey);
				const FPCGDeltaCollection* DeltaCollection = SharedStruct.IsValid() ? SharedStruct.GetPtr<const FPCGDeltaCollection>() : nullptr;

				// If not, check the node level
				if (!DeltaCollection)
				{
					FPCGSourceDataStorageKey NodeDataKey(Constants::DefaultOverrideLabel, NodeKey.Hash);
					SharedStruct = DataContainer->Get<FPCGDeltaCollection>(NodeDataKey);
					DeltaCollection = SharedStruct.IsValid() ? SharedStruct.GetPtr<const FPCGDeltaCollection>() : nullptr;
				}

				if (DeltaCollection && !DeltaCollection->IsEmpty())
				{
					// @todo_pcg: Sort deltas (edits->deletions->insertions) to avoid index instability.
					// @todo_pcg: As a future optimization pass, aggregate candidates to avoid redundant key computation.
					DeltaCollection->ForEachDelta([DeltaCollection, PCGData, &TaggedData](const FPCGDeltaKey&, const TInstancedStruct<FPCGDeltaBase>& DeltaStruct)
					{
						if (const FPCGDeltaBase* Delta = DeltaStruct.GetPtr<FPCGDeltaBase>())
						{
							if (const PCGIndexing::FPCGIndexCollection Candidates = Delta->FilterCandidates(PCGData); !Candidates.IsEmpty())
							{
								if (const int32 ResolvedIndex = Delta->Resolve(PCGData, Candidates, DeltaCollection->Settings); ResolvedIndex != INDEX_NONE)
								{
									if (Delta->UsesReplacementData())
									{
										if (UPCGData* ReplacementData = Delta->GetReplacementData())
										{
											TaggedData.Data = ReplacementData;
											// stop iterating if replacement occurred.
											return false;
										}
										else
										{
											UE_LOG(LogPCG, Error, TEXT("Delta marked as replacing but returned null replacement data"));
										}
									}
									else
									{
										Delta->Apply(PCGData, ResolvedIndex);
									}
							   }
						   }
						}
						return true;
					});
				}
			}
		}
	}
} // namespace PCG::DataOverride
