// Copyright Epic Games, Inc. All Rights Reserved.

#include "MetasoundFrontendDocumentConfiguration.h"

#include "MetasoundDocumentInterface.h"
#include "MetasoundFrontendDocument.h"
#include "MetasoundFrontendDocumentBuilder.h"
#include "MetasoundFrontendDocumentBuilderRegistry.h"


#define LOCTEXT_NAMESPACE "MetaSound"

FMetaSoundFrontendDocumentConfigurationVertexMetadata* FMetaSoundFrontendDocumentConfiguration::AddVertexMetadata(const FMetaSoundFrontendDocumentBuilder& Builder, const FGuid& NodeID)
{
	if (TInstancedStruct<FMetaSoundFrontendDocumentConfigurationVertexMetadata>* Entry = ConfigMetadata.Find(NodeID))
	{
		return Entry->GetMutablePtr();
	}

PRAGMA_DISABLE_EXPERIMENTAL_WARNINGS
	TInstancedStruct<FMetaSoundFrontendDocumentConfigurationVertexMetadata> VertexMetadata = ConstructVertexMetadata(Builder, NodeID);
PRAGMA_ENABLE_EXPERIMENTAL_WARNINGS

	if (VertexMetadata.IsValid())
	{
		return ConfigMetadata.Add(NodeID, MoveTemp(VertexMetadata)).GetMutablePtr();
	}

	return nullptr;
}

#if WITH_EDITORONLY_DATA
bool FMetaSoundFrontendDocumentConfiguration::ConfigureDocument(FMetaSoundFrontendDocumentBuilder& OutBuilder, bool bLogFailure)
{
	OutBuilder.SetIsGraphEditable(false);

	return true;
}
#endif // WITH_EDITORONLY_DATA

TInstancedStruct<FMetaSoundFrontendDocumentConfigurationVertexMetadata> FMetaSoundFrontendDocumentConfiguration::ConstructVertexMetadata(const FMetaSoundFrontendDocumentBuilder& Builder, const FGuid& NodeID) const
{
	return { };
}

bool FMetaSoundFrontendDocumentConfiguration::ContainsMetadata(const FGuid& NodeID) const
{
	return ConfigMetadata.Contains(NodeID);
}

#if WITH_EDITOR
void FMetaSoundFrontendDocumentConfiguration::OnPropertyChanged(const FPropertyChangedEvent& InEvent, FMetaSoundFrontendDocumentBuilder& OutBuilder)
{
}
#endif // WITH_EDITOR

bool FMetaSoundFrontendDocumentConfiguration::RemoveMetadata(const FGuid& NodeID)
{
	return ConfigMetadata.Remove(NodeID) > 0;
}
#undef LOCTEXT_NAMESPACE
