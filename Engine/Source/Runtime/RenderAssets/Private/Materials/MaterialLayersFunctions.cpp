// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Materials/MaterialLayersFunctions.h"

#include "Hash/xxhash.h"
#include "Materials/MaterialCookDeterminism.h"
#include "Materials/MaterialFunctionInterface.h"
#include "Serialization/ShaderKeyGenerator.h"
#include "UObject/PropertyTag.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(MaterialLayersFunctions)

#define LOCTEXT_NAMESPACE "MaterialExpression"

#if WITH_EDITOR
///////////////////////////////////////////////////////////////////////////////
// FMaterialLayersFunctionsID
///////////////////////////////////////////////////////////////////////////////

bool FMaterialLayersFunctionsID::operator==(const FMaterialLayersFunctionsID& Reference) const
{
	return LayerIDs == Reference.LayerIDs && BlendIDs == Reference.BlendIDs && LayerStates == Reference.LayerStates;
}

void FMaterialLayersFunctionsID::SerializeForDDC(FArchive& Ar)
{
	Ar << LayerIDs;
	Ar << BlendIDs;
	Ar << LayerStates;
}

void FMaterialLayersFunctionsID::UpdateHash(FXxHash64Builder& HashState) const
{
	for (const FGuid& Guid : LayerIDs)
	{
		HashState.Update((const uint8*)&Guid, sizeof(FGuid));
	}
	for (const FGuid& Guid : BlendIDs)
	{
		HashState.Update((const uint8*)&Guid, sizeof(FGuid));
	}
	HashState.Update((const uint8*)LayerStates.GetData(), LayerStates.Num() * LayerStates.GetTypeSize());
}

void FMaterialLayersFunctionsID::AppendKeyString(FUtf8StringBuilderBase& KeyString) const
{
	FShaderKeyGenerator KeyGen(KeyString);
	Append(KeyGen);
}

void FMaterialLayersFunctionsID::Append(FShaderKeyGenerator& KeyGen) const
{
	for (const FGuid& Guid : LayerIDs)
	{
		KeyGen.Append(Guid);
	}
	for (const FGuid& Guid : BlendIDs)
	{
		KeyGen.Append(Guid);
	}
	for (bool State : LayerStates)
	{
		KeyGen.AppendBoolInt(State);
	}
}
#endif // WITH_EDITOR

///////////////////////////////////////////////////////////////////////////////
// FMaterialLayersFunctions
///////////////////////////////////////////////////////////////////////////////

const FGuid FMaterialLayersFunctions::BackgroundGuid(2u, 0u, 0u, 0u);

FMaterialLayersFunctionsRuntimeData::~FMaterialLayersFunctionsRuntimeData()
{
#if WITH_EDITORONLY_DATA
	// If this is destroyed while still holding 'LegacySerializedEditorOnlyData', that means it was serialized from an 'FMaterialLayersFunctions' in some unexpected context
	// Need to find where this is happening, and update that code to properly handle LegacySerializedEditorOnlyData
	checkf(!LegacySerializedEditorOnlyData, TEXT("LegacySerializedEditorOnlyData should have been acquired by FStaticParameterSet"));
#endif
}

bool FMaterialLayersFunctionsRuntimeData::SerializeFromMismatchedTag(const FPropertyTag& Tag, FStructuredArchive::FSlot Slot)
{
#if WITH_EDITORONLY_DATA
	static const FName MaterialLayersFunctionsName("MaterialLayersFunctions");
	static const FName MaterialLayersPropertyName("MaterialLayers");
	if (Tag.GetType().IsStruct(MaterialLayersFunctionsName) &&
		Tag.Name == MaterialLayersPropertyName)
	{
		FMaterialLayersFunctions LocalMaterialLayers;
		FMaterialLayersFunctions::StaticStruct()->SerializeItem(Slot, &LocalMaterialLayers, nullptr);
		*this = MoveTemp(LocalMaterialLayers.GetRuntime());
		LegacySerializedEditorOnlyData.Reset(new FMaterialLayersFunctionsEditorOnlyData(MoveTemp(LocalMaterialLayers.EditorOnly)));
		return true;
	}
#endif // WITH_EDITORONLY_DATA
	return false;
}

#if WITH_EDITOR
const FMaterialLayersFunctionsID FMaterialLayersFunctionsRuntimeData::GetID(const FMaterialLayersFunctionsEditorOnlyData& EditorOnly) const
{
	FMaterialLayersFunctionsID Result;

	// Store the layer IDs in following format - stateID per function
	Result.LayerIDs.SetNum(Layers.Num());
	for (int i = 0; i < Layers.Num(); ++i)
	{
		const UMaterialFunctionInterface* Layer = Layers[i];
		if (Layer)
		{
			check(Layer->StateId.IsValid());
			Result.LayerIDs[i] = Layer->StateId;
		}
		else
		{
			Result.LayerIDs[i] = FGuid();
		}
	}

	// Store the blend IDs in following format - stateID per function
	Result.BlendIDs.SetNum(Blends.Num());
	for (int i = 0; i < Blends.Num(); ++i)
	{
		const UMaterialFunctionInterface* Blend = Blends[i];
		if (Blend)
		{
			check(Blend->StateId.IsValid());
			Result.BlendIDs[i] = Blend->StateId;
		}
		else
		{
			Result.BlendIDs[i] = FGuid();
		}
	}

	// Store the states copy
	Result.LayerStates = EditorOnly.LayerStates;

	return Result;
}

FString FMaterialLayersFunctions::GetStaticPermutationString() const
{
	TUtf8StringBuilder<1024> StaticKeyString;
	FShaderKeyGenerator KeyGen(StaticKeyString);
	AppendStaticPermutationKey(KeyGen);
	return FString(StaticKeyString);
}

void FMaterialLayersFunctions::AppendStaticPermutationKey(FShaderKeyGenerator& KeyGen) const
{
	GetID().Append(KeyGen);
}

void FMaterialLayersFunctions::SerializeLegacy(FArchive& Ar)
{
	FString KeyString_DEPRECATED;
	Ar << KeyString_DEPRECATED;
}

#endif // WITH_EDITOR

void FMaterialLayersFunctions::PostSerialize(const FArchive& Ar)
{
#if WITH_EDITORONLY_DATA
	if (Ar.IsLoading())
	{
		if (LayerStates_DEPRECATED.Num() > 0)
		{
			EditorOnly.LayerStates = MoveTemp(LayerStates_DEPRECATED);
		}
		if (LayerNames_DEPRECATED.Num() > 0)
		{
			EditorOnly.LayerNames = MoveTemp(LayerNames_DEPRECATED);
		}
		if (RestrictToLayerRelatives_DEPRECATED.Num() > 0)
		{
			EditorOnly.RestrictToLayerRelatives = MoveTemp(RestrictToLayerRelatives_DEPRECATED);
		}
		if (RestrictToBlendRelatives_DEPRECATED.Num() > 0)
		{
			EditorOnly.RestrictToBlendRelatives = MoveTemp(RestrictToBlendRelatives_DEPRECATED);
		}
		if (LayerGuids_DEPRECATED.Num() > 0)
		{
			EditorOnly.LayerGuids = MoveTemp(LayerGuids_DEPRECATED);
		}
		if (LayerLinkStates_DEPRECATED.Num() > 0)
		{
			EditorOnly.LayerLinkStates = MoveTemp(LayerLinkStates_DEPRECATED);
		}
		if (DeletedParentLayerGuids_DEPRECATED.Num() > 0)
		{
			EditorOnly.DeletedParentLayerGuids = MoveTemp(DeletedParentLayerGuids_DEPRECATED);
		}

		const int32 NumLayers = Layers.Num();
		if (EditorOnly.LayerGuids.Num() != NumLayers ||
			EditorOnly.LayerLinkStates.Num() != NumLayers)
		{
			EditorOnly.LayerGuids.Empty(NumLayers);
			EditorOnly.LayerLinkStates.Empty(NumLayers);

			if (NumLayers > 0)
			{
				EditorOnly.LayerGuids.Add(BackgroundGuid);
				EditorOnly.LayerLinkStates.Add(EMaterialLayerLinkState::Uninitialized);

				for (int32 i = 1; i < NumLayers; ++i)
				{
					// Need to allocate deterministic guids for layers loaded from old data
					// These guids will be saved into any child material layers that have this material as their parent,
					// But it's possible *this* material may not actually be saved in that case
					// If that happens, need to ensure that the guids remain consistent if this material is loaded again;
					// otherwise they will no longer match the guids that were saved into the child material
					EditorOnly.LayerGuids.Add(FGuid(3u, 0u, 0u, i));
					EditorOnly.LayerLinkStates.Add(EMaterialLayerLinkState::Uninitialized);
				}
			}
		}
	} // Ar.IsLoading()

#endif // WITH_EDITORONLY_DATA
}

#if WITH_EDITOR

void FMaterialLayersFunctions::AddDefaultBackgroundLayer()
{
	// Default to a non-blended "background" layer
	Layers.AddDefaulted();
	EditorOnly.LayerStates.Add(true);
	FText LayerName = FText(LOCTEXT("Background", "Background"));
	EditorOnly.LayerNames.Add(LayerName);
	EditorOnly.RestrictToLayerRelatives.Add(false);
	// Use a consistent Guid for the background layer
	// Default constructor assigning different guids will break FStructUtils::AttemptToFindUninitializedScriptStructMembers
	EditorOnly.LayerGuids.Add(BackgroundGuid);
	EditorOnly.LayerLinkStates.Add(EMaterialLayerLinkState::NotFromParent);
}

int32 FMaterialLayersFunctions::AppendBlendedLayer()
{
	const int32 LayerIndex = Layers.AddDefaulted();
	Blends.AddDefaulted();

	EditorOnly.LayerStates.Add(true);
	FText LayerName = FText::Format(LOCTEXT("LayerPrefix", "Layer {0}"), Layers.Num() - 1);
	EditorOnly.LayerNames.Add(LayerName);
	EditorOnly.RestrictToLayerRelatives.Add(false);
	EditorOnly.RestrictToBlendRelatives.Add(false);
	CookDeterminism::LogWarningIfCooking(TEXT("AppendBlendedLayer creating NewGuid"));
	EditorOnly.LayerGuids.Add(FGuid::NewGuid());
	EditorOnly.LayerLinkStates.Add(EMaterialLayerLinkState::NotFromParent);

	return LayerIndex;
}

int32 FMaterialLayersFunctions::AddLayerCopy(const FMaterialLayersFunctionsRuntimeData& Source,
	const FMaterialLayersFunctionsEditorOnlyData& SourceEditorOnly,
	int32 SourceLayerIndex,
	bool bVisible,
	EMaterialLayerLinkState LinkState)
{
	check(LinkState != EMaterialLayerLinkState::Uninitialized);
	const int32 LayerIndex = Layers.Num();

	Layers.Add(Source.Layers[SourceLayerIndex]);

	if (LayerIndex > 0)
	{
		Blends.Add(Source.Blends[SourceLayerIndex - 1]);
	}

	EditorOnly.LayerStates.Add(bVisible);
	EditorOnly.LayerNames.Add(SourceEditorOnly.LayerNames[SourceLayerIndex]);
	EditorOnly.RestrictToLayerRelatives.Add(SourceEditorOnly.RestrictToLayerRelatives[SourceLayerIndex]);

	if (LayerIndex > 0)
	{
		EditorOnly.RestrictToBlendRelatives.Add(SourceEditorOnly.RestrictToBlendRelatives[SourceLayerIndex - 1]);
	}

	EditorOnly.LayerGuids.Add(SourceEditorOnly.LayerGuids[SourceLayerIndex]);
	EditorOnly.LayerLinkStates.Add(LinkState);

	return LayerIndex;
}

void FMaterialLayersFunctions::InsertLayerCopy(const FMaterialLayersFunctionsRuntimeData& Source,
	const FMaterialLayersFunctionsEditorOnlyData& SourceEditorOnly,
	int32 SourceLayerIndex,
	EMaterialLayerLinkState LinkState,
	int32 LayerIndex)
{
	check(LinkState != EMaterialLayerLinkState::Uninitialized);
	check(LayerIndex > 0);
	Layers.Insert(Source.Layers[SourceLayerIndex], LayerIndex);
	Blends.Insert(Source.Blends[SourceLayerIndex - 1], LayerIndex - 1);
	EditorOnly.RestrictToBlendRelatives.Insert(SourceEditorOnly.RestrictToBlendRelatives[SourceLayerIndex - 1], LayerIndex - 1);
	EditorOnly.LayerStates.Insert(SourceEditorOnly.LayerStates[SourceLayerIndex], LayerIndex);
	EditorOnly.LayerNames.Insert(SourceEditorOnly.LayerNames[SourceLayerIndex], LayerIndex);
	EditorOnly.RestrictToLayerRelatives.Insert(SourceEditorOnly.RestrictToLayerRelatives[SourceLayerIndex], LayerIndex);
	EditorOnly.LayerGuids.Insert(SourceEditorOnly.LayerGuids[SourceLayerIndex], LayerIndex);
	EditorOnly.LayerLinkStates.Insert(LinkState, LayerIndex);
}

void FMaterialLayersFunctions::RemoveBlendedLayerAt(int32 Index)
{
	if (Layers.IsValidIndex(Index))
	{
		check(Layers.IsValidIndex(Index) && Blends.IsValidIndex(Index - 1));
		Layers.RemoveAt(Index);
		Blends.RemoveAt(Index - 1);

		check(EditorOnly.LayerStates.IsValidIndex(Index) &&
			EditorOnly.LayerNames.IsValidIndex(Index) &&
			EditorOnly.RestrictToLayerRelatives.IsValidIndex(Index) &&
			EditorOnly.RestrictToBlendRelatives.IsValidIndex(Index - 1));

		EditorOnly.RestrictToBlendRelatives.RemoveAt(Index - 1);

		if (EditorOnly.LayerLinkStates[Index] != EMaterialLayerLinkState::NotFromParent)
		{
			// Save the parent guid as explicitly deleted, so it's not added back
			const FGuid& LayerGuid = EditorOnly.LayerGuids[Index];
			check(!EditorOnly.DeletedParentLayerGuids.Contains(LayerGuid));
			EditorOnly.DeletedParentLayerGuids.Add(LayerGuid);
		}

		EditorOnly.LayerStates.RemoveAt(Index);
		EditorOnly.LayerNames.RemoveAt(Index);
		EditorOnly.RestrictToLayerRelatives.RemoveAt(Index);
		EditorOnly.LayerGuids.RemoveAt(Index);
		EditorOnly.LayerLinkStates.RemoveAt(Index);
	}
}

void FMaterialLayersFunctions::MoveBlendedLayer(int32 SrcLayerIndex, int32 DstLayerIndex)
{
	check(SrcLayerIndex > 0);
	check(DstLayerIndex > 0);
	if (SrcLayerIndex != DstLayerIndex)
	{
		Layers.Swap(SrcLayerIndex, DstLayerIndex);
		Blends.Swap(SrcLayerIndex - 1, DstLayerIndex - 1);
		EditorOnly.RestrictToBlendRelatives.Swap(SrcLayerIndex - 1, DstLayerIndex - 1);
		EditorOnly.LayerStates.Swap(SrcLayerIndex, DstLayerIndex);
		EditorOnly.LayerNames.Swap(SrcLayerIndex, DstLayerIndex);
		EditorOnly.RestrictToLayerRelatives.Swap(SrcLayerIndex, DstLayerIndex);
		EditorOnly.LayerGuids.Swap(SrcLayerIndex, DstLayerIndex);
		EditorOnly.LayerLinkStates.Swap(SrcLayerIndex, DstLayerIndex);
	}
}

void FMaterialLayersFunctions::UnlinkLayerFromParent(int32 Index)
{
	if (EditorOnly.LayerLinkStates[Index] == EMaterialLayerLinkState::LinkedToParent)
	{
		EditorOnly.LayerLinkStates[Index] = EMaterialLayerLinkState::UnlinkedFromParent;
	}
}

bool FMaterialLayersFunctions::IsLayerLinkedToParent(int32 Index) const
{
	if (EditorOnly.LayerLinkStates.IsValidIndex(Index))
	{
		return EditorOnly.LayerLinkStates[Index] == EMaterialLayerLinkState::LinkedToParent;
	}
	return false;
}

void FMaterialLayersFunctions::RelinkLayersToParent()
{
	for (int32 Index = 0; Index < EditorOnly.LayerLinkStates.Num(); ++Index)
	{
		if (EditorOnly.LayerLinkStates[Index] == EMaterialLayerLinkState::UnlinkedFromParent)
		{
			EditorOnly.LayerLinkStates[Index] = EMaterialLayerLinkState::LinkedToParent;
		}
	}
	EditorOnly.DeletedParentLayerGuids.Empty();
}

bool FMaterialLayersFunctions::HasAnyUnlinkedLayers() const
{
	if (EditorOnly.DeletedParentLayerGuids.Num() > 0)
	{
		return true;
	}
	for (int32 Index = 0; Index < EditorOnly.LayerLinkStates.Num(); ++Index)
	{
		if (EditorOnly.LayerLinkStates[Index] == EMaterialLayerLinkState::UnlinkedFromParent)
		{
			return true;
		}
	}
	return false;
}

void FMaterialLayersFunctionsEditorOnlyData::LinkAllLayersToParent()
{
	for (int32 Index = 0; Index < LayerLinkStates.Num(); ++Index)
	{
		LayerLinkStates[Index] = EMaterialLayerLinkState::LinkedToParent;
	}
}

bool FMaterialLayersFunctions::MatchesParent(const FMaterialLayersFunctionsRuntimeData& Runtime,
	const FMaterialLayersFunctionsEditorOnlyData& EditorOnly,
	const FMaterialLayersFunctionsRuntimeData& ParentRuntime,
	const FMaterialLayersFunctionsEditorOnlyData& ParentEditorOnly)
{
	if (Runtime.Layers.Num() != ParentRuntime.Layers.Num())
	{
		return false;
	}

	for (int32 LayerIndex = 0; LayerIndex < Runtime.Layers.Num(); ++LayerIndex)
	{
		const EMaterialLayerLinkState LinkState = EditorOnly.LayerLinkStates[LayerIndex];
		if (LinkState != EMaterialLayerLinkState::LinkedToParent)
		{
			return false;
		}

		const FGuid& LayerGuid = EditorOnly.LayerGuids[LayerIndex];
		const int32 ParentLayerIndex = ParentEditorOnly.LayerGuids.Find(LayerGuid);
		if (ParentLayerIndex != LayerIndex)
		{
			return false;
		}

		// Possible for LayerStates arrays to be empty, if this is cooked data
		// We assume all cooked layers are visible
		const bool bLayerVisible = (EditorOnly.LayerStates.Num() > 0) ? EditorOnly.LayerStates[LayerIndex] : true;
		const bool bParentLayerVisible = (ParentEditorOnly.LayerStates.Num() > 0) ? ParentEditorOnly.LayerStates[ParentLayerIndex] : true;
		if (bLayerVisible != bParentLayerVisible)
		{
			return false;
		}
		if (Runtime.Layers[LayerIndex] != ParentRuntime.Layers[ParentLayerIndex])
		{
			return false;
		}

		if (LayerIndex > 0 && Runtime.Blends[LayerIndex - 1] != ParentRuntime.Blends[ParentLayerIndex - 1])
		{
			return false;
		}

		// Asset picker restrictions are only stored with an override, so a child that changed them does not match. Cooked data can have none.
		if (EditorOnly.RestrictToLayerRelatives.IsValidIndex(LayerIndex) && ParentEditorOnly.RestrictToLayerRelatives.IsValidIndex(ParentLayerIndex)
			&& EditorOnly.RestrictToLayerRelatives[LayerIndex] != ParentEditorOnly.RestrictToLayerRelatives[ParentLayerIndex])
		{
			return false;
		}
		if (LayerIndex > 0 && EditorOnly.RestrictToBlendRelatives.IsValidIndex(LayerIndex - 1) && ParentEditorOnly.RestrictToBlendRelatives.IsValidIndex(ParentLayerIndex - 1)
			&& EditorOnly.RestrictToBlendRelatives[LayerIndex - 1] != ParentEditorOnly.RestrictToBlendRelatives[ParentLayerIndex - 1])
		{
			return false;
		}
	}

	return true;
}

bool FMaterialLayersFunctions::ResolveParent(const FMaterialLayersFunctionsRuntimeData& ParentRuntime,
	const FMaterialLayersFunctionsEditorOnlyData& ParentEditorOnly,
	FMaterialLayersFunctionsRuntimeData& Runtime,
	FMaterialLayersFunctionsEditorOnlyData& EditorOnly,
	TArray<int32>& OutRemapLayerIndices)
{
	check(EditorOnly.LayerGuids.Num() == Runtime.Layers.Num());
	check(EditorOnly.LayerLinkStates.Num() == Runtime.Layers.Num());

	FMaterialLayersFunctions ResolvedLayers;
	TArray<int32> ParentLayerIndices;

	ResolvedLayers.Empty();

	bool bHasUninitializedLinks = false;
	for (int32 LayerIndex = 0; LayerIndex < Runtime.Layers.Num(); ++LayerIndex)
	{
		const FText& LayerName = EditorOnly.LayerNames[LayerIndex];
		const FGuid& LayerGuid = EditorOnly.LayerGuids[LayerIndex];
		const bool bLayerVisible = EditorOnly.LayerStates[LayerIndex];
		const EMaterialLayerLinkState LinkState = EditorOnly.LayerLinkStates[LayerIndex];

		int32 ParentLayerIndex = INDEX_NONE;
		if (LinkState == EMaterialLayerLinkState::Uninitialized)
		{
			bHasUninitializedLinks = true;
			if (LayerIndex == 0)
			{
				// Base layer must match against base layer
				if (ParentRuntime.Layers.Num() > 0)
				{
					ParentLayerIndex = 0;
				}
			}
			else
			{
				for (int32 CheckLayerIndex = 1; CheckLayerIndex < ParentRuntime.Layers.Num(); ++CheckLayerIndex)
				{
					// check if name matches, and if we haven't already linked to this parent layer
					if (LayerName.EqualTo(ParentEditorOnly.LayerNames[CheckLayerIndex]) &&
						!ParentLayerIndices.Contains(CheckLayerIndex))
					{
						ParentLayerIndex = CheckLayerIndex;
						break;
					}
				}
			}

			int32 ResolvedLayerIndex = INDEX_NONE;
			if (ParentLayerIndex == INDEX_NONE)
			{
				// Didn't find layer in the parent, assume it's local to this material
				ResolvedLayerIndex = ResolvedLayers.AddLayerCopy(Runtime, EditorOnly, LayerIndex, bLayerVisible, EMaterialLayerLinkState::NotFromParent);
				ParentLayerIndices.Add(INDEX_NONE);
			}
			else
			{
				// See if we match layer in parent
				if (Runtime.Layers[LayerIndex] == ParentRuntime.Layers[ParentLayerIndex]
					&& (LayerIndex == 0 || Runtime.Blends[LayerIndex - 1] == ParentRuntime.Blends[ParentLayerIndex - 1]))
				{
					// Parent layer matches, so link to parent
					ResolvedLayerIndex = ResolvedLayers.AddLayerCopy(ParentRuntime, ParentEditorOnly, ParentLayerIndex, bLayerVisible, EMaterialLayerLinkState::LinkedToParent);
				}
				else
				{
					// Parent layer does NOT match, so make the child overriden
					ResolvedLayerIndex = ResolvedLayers.AddLayerCopy(Runtime, EditorOnly, LayerIndex, bLayerVisible, EMaterialLayerLinkState::UnlinkedFromParent);
					ResolvedLayers.EditorOnly.LayerGuids[ResolvedLayerIndex] = ParentEditorOnly.LayerGuids[ParentLayerIndex]; // Still need to match guid to parent
				}

				check(!ParentLayerIndices.Contains(ParentLayerIndex));
				ParentLayerIndices.Add(ParentLayerIndex);
			}

			// If link state is Uninitialized, we *always* need to accept the layer in some way, otherwise we risk changing legacy data when loading in new engine
			check(ResolvedLayerIndex != INDEX_NONE);
		}
		else if (LinkState == EMaterialLayerLinkState::LinkedToParent)
		{
			check(LayerGuid.IsValid());
			ParentLayerIndex = ParentEditorOnly.LayerGuids.Find(LayerGuid);
			if (ParentLayerIndex != INDEX_NONE)
			{
				// Layer comes from parent
				ResolvedLayers.AddLayerCopy(ParentRuntime, ParentEditorOnly, ParentLayerIndex, bLayerVisible, EMaterialLayerLinkState::LinkedToParent);
				check(!ParentLayerIndices.Contains(ParentLayerIndex));
				ParentLayerIndices.Add(ParentLayerIndex);
			}
			// if we didn't find the layer in the parent, that means it was deleted from parent...so it's also deleted in the child
		}
		else
		{
			// layer not connected to parent
			check(LayerGuid.IsValid());
			check(LinkState == EMaterialLayerLinkState::UnlinkedFromParent || LinkState == EMaterialLayerLinkState::NotFromParent);

			if (LinkState == EMaterialLayerLinkState::UnlinkedFromParent)
			{
				// If we are unlinked from parent, track the layer index we were previously linked to
				ParentLayerIndex = ParentEditorOnly.LayerGuids.Find(LayerGuid);
			}
			check(ParentLayerIndex == INDEX_NONE || !ParentLayerIndices.Contains(ParentLayerIndex));

			// Update the link state, depending on if we can find this layer in the parent
			ResolvedLayers.AddLayerCopy(Runtime, EditorOnly, LayerIndex, bLayerVisible, (ParentLayerIndex == INDEX_NONE) ? EMaterialLayerLinkState::NotFromParent : EMaterialLayerLinkState::UnlinkedFromParent);
			ParentLayerIndices.Add(ParentLayerIndex);
		}
	}

	check(ResolvedLayers.Layers.Num() == ParentLayerIndices.Num());

	// See if parent has any added layers
	for (int32 ParentLayerIndex = 1; ParentLayerIndex < ParentRuntime.Layers.Num(); ++ParentLayerIndex)
	{
		if (ParentLayerIndices.Contains(ParentLayerIndex))
		{
			// We already linked this layer to an existing child layer
			continue;
		}

		const FGuid& ParentLayerGuid = ParentEditorOnly.LayerGuids[ParentLayerIndex];
		if (EditorOnly.DeletedParentLayerGuids.Contains(ParentLayerGuid))
		{
			// Parent layer was previously explicitly overiden/deleted
			ResolvedLayers.EditorOnly.DeletedParentLayerGuids.Add(ParentLayerGuid);
			continue;
		}

		if (bHasUninitializedLinks)
		{
			// If we had any unitialized links, this means we're loading data saved by a previous version of UE
			// In this case, we have no way of determining if this layer was added to parent (and should therefore be kept),
			// or if this layer was explicitly deleted from child (and should therefore remain deleted).
			// In order to avoid needlessly changing legacy materials, we assume the layer was explicitly deleted, so we keep it deleted here
			// If desired, the relink functionality in the editor should allow it to be brought back
			ResolvedLayers.EditorOnly.DeletedParentLayerGuids.Add(ParentLayerGuid);
			continue;
		}

		// Find the layer before the newly inserted layer...we insert the new layer in the child at this same position
		int32 InsertLayerIndex = INDEX_NONE;
		{
			int32 CheckLayerIndex = ParentLayerIndex;
			while (InsertLayerIndex == INDEX_NONE)
			{
				--CheckLayerIndex;
				if (CheckLayerIndex == 0)
				{
					InsertLayerIndex = 0;
				}
				else
				{
					InsertLayerIndex = ParentLayerIndices.Find(CheckLayerIndex);
				}
			}
		}

		ParentLayerIndices.Insert(ParentLayerIndex, InsertLayerIndex + 1);
		ResolvedLayers.InsertLayerCopy(ParentRuntime, ParentEditorOnly, ParentLayerIndex, EMaterialLayerLinkState::LinkedToParent, InsertLayerIndex + 1);
	}

	bool bUpdatedLayerIndices = Runtime.Layers.Num() != ResolvedLayers.Layers.Num() ||
		EditorOnly.DeletedParentLayerGuids.Num() != ResolvedLayers.EditorOnly.DeletedParentLayerGuids.Num();

	OutRemapLayerIndices.SetNumUninitialized(Runtime.Layers.Num());
	for (int32 PrevLayerIndex = 0; PrevLayerIndex < Runtime.Layers.Num(); ++PrevLayerIndex)
	{
		const FGuid& LayerGuid = EditorOnly.LayerGuids[PrevLayerIndex];
		const int32 ResolvedLayerIndex = ResolvedLayers.EditorOnly.LayerGuids.Find(LayerGuid);
		OutRemapLayerIndices[PrevLayerIndex] = ResolvedLayerIndex;

		if (PrevLayerIndex != ResolvedLayerIndex)
		{
			bUpdatedLayerIndices = true;
		}
	}

	Runtime = MoveTemp(static_cast<FMaterialLayersFunctionsRuntimeData&>(ResolvedLayers));
	EditorOnly = MoveTemp(ResolvedLayers.EditorOnly);

	return bUpdatedLayerIndices;
}

void FMaterialLayersFunctions::Validate(const FMaterialLayersFunctionsRuntimeData& Runtime, const FMaterialLayersFunctionsEditorOnlyData& EditorOnly)
{
	if (Runtime.Layers.Num() > 0)
	{
		check(Runtime.Blends.Num() == Runtime.Layers.Num() - 1);
		check(Runtime.Layers.Num() == EditorOnly.LayerStates.Num());
		check(Runtime.Layers.Num() == EditorOnly.LayerNames.Num());
		check(Runtime.Layers.Num() == EditorOnly.LayerGuids.Num());
		check(Runtime.Layers.Num() == EditorOnly.LayerLinkStates.Num());
	}
}

#endif // WITH_EDITOR

#undef LOCTEXT_NAMESPACE
