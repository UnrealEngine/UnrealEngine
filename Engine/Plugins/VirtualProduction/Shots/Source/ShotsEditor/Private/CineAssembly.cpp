// Copyright Epic Games, Inc. All Rights Reserved.

#include "CineAssembly.h"
#include "UObject/AssetRegistryTagsContext.h"

#define LOCTEXT_NAMESPACE "CineAssembly"

const FName UCineAssembly::AssetRegistryTag_AssemblyType = "AssemblyType";

const UCineAssemblySchema* UCineAssembly::GetSchema() const
{
	return BaseSchema.Get();
}

void UCineAssembly::SetSchema(UCineAssemblySchema* InSchema)
{
	// If the assembly already has a base schema set, do not overwrite it
	if (BaseSchema)
	{
		return;
	}
	BaseSchema = InSchema;
}

void UCineAssembly::GetAssetRegistryTags(FAssetRegistryTagsContext Context) const
{
	Super::GetAssetRegistryTags(Context);

	const FString AssemblyType = BaseSchema ? BaseSchema->SchemaName : TEXT("");
	Context.AddTag(FAssetRegistryTag(AssetRegistryTag_AssemblyType, AssemblyType, FAssetRegistryTag::ETagType::TT_Alphabetical, FAssetRegistryTag::TD_None));

	for (const TPair<FName, FString>& Pair : CustomMetadata)
	{
		if (!Pair.Key.IsNone() && !Pair.Value.IsEmpty())
		{
			Context.AddTag(FAssetRegistryTag(Pair.Key, Pair.Value, FAssetRegistryTag::ETagType::TT_Alphabetical, FAssetRegistryTag::TD_None));
		}
	}
}

void UCineAssembly::GetAssetRegistryTagMetadata(TMap<FName, FAssetRegistryTagMetadata>& OutMetadata) const
{
	Super::GetAssetRegistryTagMetadata(OutMetadata);

	OutMetadata.Add(AssetRegistryTag_AssemblyType, FAssetRegistryTagMetadata()
		.SetDisplayName(LOCTEXT("AssemblyType_Label", "AssemblyType"))
		.SetTooltip(LOCTEXT("AssemblyType_Tooltip", "The assembly type of this instance"))
	);
}

#undef LOCTEXT_NAMESPACE
