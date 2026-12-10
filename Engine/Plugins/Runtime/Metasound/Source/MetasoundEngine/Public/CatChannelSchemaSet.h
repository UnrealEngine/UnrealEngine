// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Containers/Array.h"
#include "Engine/DataAsset.h"
#include "MetasoundChannelAgnosticDataSchemas.h"
#include "StructUtils/InstancedStruct.h"
#include "UObject/ObjectMacros.h"

#include "CatChannelSchemaSet.generated.h"

#define UE_API METASOUNDENGINE_API

/**
 * Cooked source for the concrete Channel Agnostic Type (CAT) formats -- replaces the loose .json so it
 * deploys reliably on every platform and its FText FriendlyName fields localize via the asset gather.
 * Schemas are stored as the runtime FCat*DataSchema structs directly (boxed in TInstancedStruct), so
 * there are no parallel "row" structs to keep in sync. ConvertToSchemas() buckets them into the
 * per-family arrays an FCatSchemaSet views for RegisterCatSchemas.
 */
UCLASS(MinimalAPI, BlueprintType, meta = (DisplayName = "CAT Channel Schema Set"))
class UCatChannelSchemaSet : public UDataAsset
{
	GENERATED_BODY()

public:
	// The concrete CAT schemas (one per format): each is a FCatDiscrete/Soundfield/CompositeDataSchema.
	// ExcludeBaseStruct keeps the abstract FCatDataTypeSchema base out of the details-panel type picker.
	UPROPERTY(EditAnywhere, Category = "CAT", meta = (ExcludeBaseStruct))
	TArray<TInstancedStruct<FCatDataTypeSchema>> Schemas;

	// The speaker list. Formats may only name these, and take their default directions and display names from them.
	UPROPERTY(EditAnywhere, Category = "CAT")
	TArray<FCatSpeakerSchema> Speakers;

	// Bucket the polymorphic Schemas into the per-family runtime arrays that back an FCatSchemaSet for
	// Metasound::RegisterCatSchemas. FamilyType is (re)derived from the concrete struct type so it
	// cannot drift from the family. The output arrays own the data for the FCatSchemaSet views.
	UE_API void ConvertToSchemas(
		TArray<FCatDiscreteDataSchema>& OutDiscrete,
		TArray<FCatSoundfieldDataSchema>& OutSoundfield,
		TArray<FCatCompositeDataSchema>& OutComposite) const;
};

#undef UE_API
