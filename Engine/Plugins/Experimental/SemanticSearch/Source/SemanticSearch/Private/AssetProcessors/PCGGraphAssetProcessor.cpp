// Copyright Epic Games, Inc. All Rights Reserved.

#include "AssetProcessors/PCGGraphAssetProcessor.h"

#include "AssetProcessors/AssetProcessorUtils.h"

#include "AssetRegistry/AssetData.h"
#include "Dom/JsonObject.h"
#include "JsonObjectConverter.h"

#include "PCGGraph.h"
#include "PCGToolset.h"
#include "PCGToolsetCustomTypes.h"

namespace UE::SemanticSearch::Private
{

UClass& FPCGGraphProcessor::GetSupportedClass() const
{
	return *UPCGGraph::StaticClass();
}

bool FPCGGraphProcessor::SupportDerivedClasses() const
{
	return false;
}

TSharedPtr<FJsonObject> FPCGGraphProcessor::GetGraphJson(const TSharedRef<const FAssetData>& InAsset) const
{
	const UPCGGraph* Graph = Cast<UPCGGraph>(InAsset->GetAsset());
	if (!Graph)
	{
		return nullptr;
	}

	const FPCGGraphStructure Structure = UPCGToolset::GetGraphStructure(Graph);

	// Serialize with SkipStandardizeCase so the JSON keys mirror FPCGGraphStructure's
	// UPROPERTY names exactly (PascalCase). Saves the trim below from having to chase
	// the default camelCase-first-letter standardization.
	TSharedRef<FJsonObject> Json = MakeShared<FJsonObject>();
	if (!FJsonObjectConverter::UStructToJsonObject(
			FPCGGraphStructure::StaticStruct(), &Structure, Json,
			/*CheckFlags=*/0, /*SkipFlags=*/0,
			/*ExportCb=*/nullptr,
			EJsonObjectConversionFlags::SkipStandardizeCase))
	{
		return nullptr;
	}

	// Trim per-node JSON to keep the captioning payload under the model's input
	// context. Metadata-heavy nodes (PCGMetadataMaths, PCGMetadataVector, ...) emit
	// large ParamOverrides bags that can dominate the payload and time the request
	// out. We keep the semantic skeleton (Name, NodeType, non-trivial Title,
	// non-empty Comment, edges) and drop layout / identity bookkeeping plus the
	// per-node parameter overrides.
	// Worth revisiting and optimizing as we test more thoroughly the load on the 
	// captioning service (dynamic trimming? can we afford to keep more for smaller graph?...)
	const TArray<TSharedPtr<FJsonValue>>* Nodes = nullptr;
	if (Json->TryGetArrayField(TEXT("Nodes"), Nodes))
	{
		for (const TSharedPtr<FJsonValue>& NodeValue : *Nodes)
		{
			const TSharedPtr<FJsonObject>* NodeObjectPtr = nullptr;
			if (!NodeValue.IsValid() || !NodeValue->TryGetObject(NodeObjectPtr) || !NodeObjectPtr || !NodeObjectPtr->IsValid())
			{
				continue;
			}
			FJsonObject& Node = **NodeObjectPtr;

			Node.RemoveField(TEXT("Path"));
			Node.RemoveField(TEXT("Position"));
			Node.RemoveField(TEXT("bEnabled"));
			Node.RemoveField(TEXT("ParamOverrides"));

			FString Comment;
			if (Node.TryGetStringField(TEXT("Comment"), Comment) && Comment.TrimStartAndEnd().IsEmpty())
			{
				Node.RemoveField(TEXT("Comment"));
			}

			FString Title;
			if (Node.TryGetStringField(TEXT("Title"), Title))
			{
				FString Name;
				FString NodeType;
				Node.TryGetStringField(TEXT("Name"), Name);
				Node.TryGetStringField(TEXT("NodeType"), NodeType);
				if (Title.Equals(Name) || Title.Equals(NodeType))
				{
					Node.RemoveField(TEXT("Title"));
				}
			}
		}
	}

	return Json;
}

TSharedPtr<FJsonObject> FPCGGraphProcessor::GetMetadata(const TSharedRef<const FAssetData>& InAsset) const
{
	TSharedPtr<FJsonObject> Metadata = MakeShared<FJsonObject>();

	// Title is only meaningful when the author opted into overriding it.
	FString OverrideTitle;
	if (InAsset->GetTagValue(FName(TEXT("bOverrideTitle")), OverrideTitle) && OverrideTitle == TEXT("True"))
	{
		SetMetadata(Metadata, InAsset, FName(TEXT("Title")), TEXTVIEW("Title"));
	}

	SetMetadata(Metadata, InAsset, FName(TEXT("Category")), TEXTVIEW("Category"));
	SetMetadata(Metadata, InAsset, FName(TEXT("bIsTemplate")), TEXTVIEW("Is Template"));
	SetMetadata(Metadata, InAsset, FName(TEXT("GraphUsageContext")), TEXTVIEW("Usage"));

	return Metadata;
}

}
