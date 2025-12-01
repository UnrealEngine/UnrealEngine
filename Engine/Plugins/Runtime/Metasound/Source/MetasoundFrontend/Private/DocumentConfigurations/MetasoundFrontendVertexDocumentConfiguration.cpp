// Copyright Epic Games, Inc. All Rights Reserved.

#include "DocumentConfigurations/MetasoundFrontendDocumentVertexConfiguration.h"

#include "MetasoundDocumentInterface.h"
#include "MetasoundFrontendDocument.h"
#include "MetasoundFrontendDocumentBuilder.h"
#include "MetasoundFrontendDocumentBuilderRegistry.h"


#define LOCTEXT_NAMESPACE "MetaSound"

FMetaSoundFrontendDocumentConfigurationVertexMetadata* FMetaSoundFrontendDocumentVertexConfiguration::AddVertexMetadata(const FMetaSoundFrontendDocumentBuilder& Builder, const FGuid& NodeID)
{
	if (TInstancedStruct<FMetaSoundFrontendDocumentConfigurationVertexMetadata>* Entry = VertexMetadata.Find(NodeID))
	{
		return Entry->GetMutablePtr();
	}

PRAGMA_DISABLE_EXPERIMENTAL_WARNINGS
	TInstancedStruct<FMetaSoundFrontendDocumentConfigurationVertexMetadata> NewMetadata = ConstructVertexMetadata(Builder, NodeID);
PRAGMA_ENABLE_EXPERIMENTAL_WARNINGS

	if (NewMetadata.IsValid())
	{
		return VertexMetadata.Add(NodeID, MoveTemp(NewMetadata)).GetMutablePtr();
	}

	return nullptr;
}

TInstancedStruct<FMetaSoundFrontendDocumentConfigurationVertexMetadata> FMetaSoundFrontendDocumentVertexConfiguration::ConstructVertexMetadata(const FMetaSoundFrontendDocumentBuilder& Builder, const FGuid& NodeID) const
{
	return { };
}

bool FMetaSoundFrontendDocumentVertexConfiguration::ContainsVertexMetadata(const FGuid& NodeID) const
{
	return VertexMetadata.Contains(NodeID);
}

bool FMetaSoundFrontendDocumentVertexConfiguration::RemoveVertexMetadata(const FGuid& NodeID)
{
	return VertexMetadata.Remove(NodeID) > 0;
}
#undef LOCTEXT_NAMESPACE
