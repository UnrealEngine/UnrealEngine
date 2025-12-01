// Copyright Epic Games, Inc. All Rights Reserved.
#pragma once

#include "MetasoundFrontendDocumentConfiguration.h"

#include "MetasoundFrontendDocumentVertexConfiguration.generated.h"

#define UE_API METASOUNDFRONTEND_API

// Forward Declarations
struct FMetaSoundFrontendDocumentBuilder;


// Vertex metadata displayed on MetaSound inputs & outputs pertaining to a given configuration.
USTRUCT(BlueprintType)
struct FMetaSoundFrontendDocumentConfigurationVertexMetadata
{
	GENERATED_BODY()

private:
	UPROPERTY()
	FGuid NodeID;

public:
	FMetaSoundFrontendDocumentConfigurationVertexMetadata() = default;
	FMetaSoundFrontendDocumentConfigurationVertexMetadata(const FGuid& InNodeID)
		: NodeID(InNodeID)
	{
	}

	virtual ~FMetaSoundFrontendDocumentConfigurationVertexMetadata() = default;

	UE_EXPERIMENTAL(5.8, "Document Configuration is in active development and subject to change")
	const FGuid& GetNodeID() const { return NodeID; }

#if WITH_EDITOR
	// If true, default values are directly editable if the parent configuration lists member editing as enabled.
	UE_EXPERIMENTAL(5.8, "Document Configuration is in active development and subject to change")
	virtual bool IsDefaultEditable() const { return true; }
#endif // WITH_EDITOR

	UE_EXPERIMENTAL(5.8, "Document Configuration is in active development and subject to change")
	virtual void OnDefaultReset(const FMetaSoundFrontendDocumentBuilder& Builder) { }

	UE_EXPERIMENTAL(5.8, "Document Configuration is in active development and subject to change")
	virtual void OnDefaultUpdated(const FMetaSoundFrontendDocumentBuilder& Builder) { }

#if WITH_EDITOR
	UE_EXPERIMENTAL(5.8, "Document Configuration is in active development and subject to change")
	virtual void OnPropertyChanged(const FPropertyChangedEvent& InEvent, FMetaSoundFrontendDocumentBuilder& OutBuilder) { }
#endif // WITH_EDITOR
};

// Configuration of a MetaSound that stores vertex (input or output) Metadata to display alongside native properties in MetaSound vertex editors.
USTRUCT(BlueprintType, meta = (Hidden))
struct FMetaSoundFrontendDocumentVertexConfiguration : public FMetaSoundFrontendDocumentConfiguration
{
	GENERATED_BODY()

	virtual ~FMetaSoundFrontendDocumentVertexConfiguration() = default;

	// Creates and stores new VertexMetadata with the provided NodeID. Overwrites if metadata already exists with
	// default constructed VertexMetadata if configuration supports Metadata.
	UE_INTERNAL FMetaSoundFrontendDocumentConfigurationVertexMetadata* AddVertexMetadata(const FMetaSoundFrontendDocumentBuilder& Builder, const FGuid& NodeID);

	// Creates and stores new VertexMetadata with the provided type and name, asserting that the type created by the overloaded configuration
	// matches the template type. Overwrites if metadata already exists with default constructed VertexMetadata. Returns null if configuration
	// does not support Metadata.
	template <typename TConfigVertexMetadata>
	UE_INTERNAL TConfigVertexMetadata* AddVertexMetadata(const FMetaSoundFrontendDocumentBuilder& Builder, const FGuid& NodeID)
	{
		if (TInstancedStruct<FMetaSoundFrontendDocumentConfigurationVertexMetadata>* Entry = VertexMetadata.Find(NodeID))
		{
			return &Entry->GetMutable<TConfigVertexMetadata>();
		}

PRAGMA_DISABLE_EXPERIMENTAL_WARNINGS
		TInstancedStruct<FMetaSoundFrontendDocumentConfigurationVertexMetadata> NewMetadata = ConstructVertexMetadata(Builder, NodeID);
PRAGMA_ENABLE_EXPERIMENTAL_WARNINGS

		if (NewMetadata.IsValid())
		{
			return &VertexMetadata.Add(NodeID, MoveTemp(NewMetadata)).GetMutable<TConfigVertexMetadata>();
		}

		return nullptr;
	}

	// Returns whether or not there is existing Metadata with the given NodeID.
	UE_API bool ContainsVertexMetadata(const FGuid& NodeID) const;

	// Helper function to returns VertexMetadata with the provided class type and name and cast to underlying config type.
	template <typename TConfigVertexMetadata = FMetaSoundFrontendDocumentConfigurationVertexMetadata>
	UE_INTERNAL TConfigVertexMetadata* FindVertexMetadata(const FGuid& NodeID)
	{
		if (TInstancedStruct<FMetaSoundFrontendDocumentConfigurationVertexMetadata>* Entry = VertexMetadata.Find(NodeID))
		{
			return Entry->GetMutablePtr<TConfigVertexMetadata>();
		}

		return nullptr;
	}

	// Helper function to returns VertexMetadata with the provided class type and name and cast to underlying config type.
	template <typename TConfigVertexMetadata = FMetaSoundFrontendDocumentConfigurationVertexMetadata>
	const TConfigVertexMetadata* FindConstVertexMetadata(const FGuid& NodeID) const
	{
		if (const TInstancedStruct<FMetaSoundFrontendDocumentConfigurationVertexMetadata>* Entry = VertexMetadata.Find(NodeID))
		{
			return Entry->GetPtr<TConfigVertexMetadata>();
		}

		return nullptr;
	}

	const UScriptStruct* GetVertexMetadataStruct(const FGuid& NodeID) const
	{
		if (const TInstancedStruct<FMetaSoundFrontendDocumentConfigurationVertexMetadata>* Entry = VertexMetadata.Find(NodeID))
		{
			return Entry->GetScriptStruct();
		}

		return nullptr;
	}

	// Removes VertexMetadata with the provided NodeID. Returns if Metadata was found and removed or not.
	UE_EXPERIMENTAL(5.8, "Document Configuration is in active development and subject to change")
	UE_API bool RemoveVertexMetadata(const FGuid& NodeID);

protected:
	UE_EXPERIMENTAL(5.8, "Document Configuration is in active development and subject to change")
	UE_API virtual TInstancedStruct<FMetaSoundFrontendDocumentConfigurationVertexMetadata> ConstructVertexMetadata(const FMetaSoundFrontendDocumentBuilder& Builder, const FGuid& NodeID) const;

private:
	UPROPERTY()
	TMap<FGuid, TInstancedStruct<FMetaSoundFrontendDocumentConfigurationVertexMetadata>> VertexMetadata;
};

// Convenience, less verbose aliases
namespace Metasound::Frontend
{
	using FDocumentVertexConfiguration = FMetaSoundFrontendDocumentVertexConfiguration;
	using FDocumentConfigurationVertexMetadata = FMetaSoundFrontendDocumentConfigurationVertexMetadata;
} // namespace Metasound::Frontend;

#undef UE_API
