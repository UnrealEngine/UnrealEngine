// Copyright Epic Games, Inc. All Rights Reserved.
#pragma once

#include "Containers/Set.h"
#include "Internationalization/Text.h"
#include "Misc/Guid.h"
#include "StructUtils/InstancedStruct.h"
#include "Templates/SubclassOf.h"
#include "UObject/NameTypes.h"
#include "UObject/NoExportTypes.h"
#include "UObject/ScriptInterface.h"

#include "MetasoundFrontendDocumentConfiguration.generated.h"

#define UE_API METASOUNDFRONTEND_API

// Forward Declarations
struct FMetaSoundFrontendDocumentBuilder;
class UMetaSoundFrontendMemberMetadata;

enum class EMetasoundFrontendClassType : uint8;


// Vertex metadata displayed on MetaSound inputs & outputs pertaining to a given configuration.
USTRUCT()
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

	UE_EXPERIMENTAL(5.8, "Document Configuration is in active development and subject to change")
	virtual void OnDefaultReset(const FMetaSoundFrontendDocumentBuilder& Builder) { }

	UE_EXPERIMENTAL(5.8, "Document Configuration is in active development and subject to change")
	virtual void OnDefaultUpdated(const FMetaSoundFrontendDocumentBuilder& Builder) { }
};

// Configuration of a MetaSound, used to define procedural behavior when making modifications
// to a MetaSound prior to serialization. Configurations enable MetaSounds to be procedurally
// generated at edit and cook-time to adhere to a specific design or topology anytime a given
// configuration or its respective properties are changed, enabling faster and more accurate
// iteration where fully-customized MetaSound edit behavior is not desired.
USTRUCT()
struct FMetaSoundFrontendDocumentConfiguration
{
	GENERATED_BODY()

	virtual ~FMetaSoundFrontendDocumentConfiguration() = default;

	// Creates and stores new ConfigMetadata with the provided NodeID. Overwrites if metadata already exists with
	// default constructed ConfigMetadata if configuration supports Metadata.
	UE_EXPERIMENTAL(5.8, "Document Configuration is in active development and subject to change")
	UE_API FMetaSoundFrontendDocumentConfigurationVertexMetadata* AddVertexMetadata(const FMetaSoundFrontendDocumentBuilder& Builder, const FGuid& NodeID);

	// Creates and stores new ConfigMetadata with the provided type and name, asserting that the type created by the overloaded configuration
	// matches the template type. Overwrites if metadata already exists with default constructed ConfigMetadata. Returns null if configuration
	// does not support Metadata.
	template <typename TConfigVertexMetadata = FMetaSoundFrontendDocumentConfigurationVertexMetadata>
	TConfigVertexMetadata* AddVertexMetadata(const FMetaSoundFrontendDocumentBuilder& Builder, const FGuid& NodeID)
	{
		if (TInstancedStruct<FMetaSoundFrontendDocumentConfigurationVertexMetadata>* Entry = ConfigMetadata.Find(NodeID))
		{
			return &Entry->GetMutable<TConfigVertexMetadata>();
		}

PRAGMA_DISABLE_EXPERIMENTAL_WARNINGS
		TInstancedStruct<FMetaSoundFrontendDocumentConfigurationVertexMetadata> NewMetadata = ConstructVertexMetadata(Builder, NodeID);
PRAGMA_ENABLE_EXPERIMENTAL_WARNINGS
		if (NewMetadata.IsValid())
		{
			return &ConfigMetadata.Add(NodeID, MoveTemp(NewMetadata)).GetMutable<TConfigVertexMetadata>();
		}

		return nullptr;
	}

#if WITH_EDITORONLY_DATA
	// Executes document configuration. Returns true if document configuration was successful, false if not.
	UE_EXPERIMENTAL(5.8, "Document Configuration is in active development and subject to change")
	UE_API virtual bool ConfigureDocument(FMetaSoundFrontendDocumentBuilder& OutBuilder, bool bLogFailure);
#endif // WITH_EDITORONLY_DATA

	// Returns whether or not there is existing Metadata with the given NodeID.
	UE_EXPERIMENTAL(5.8, "Document Configuration is in active development and subject to change")
	UE_API bool ContainsMetadata(const FGuid& NodeID) const;

	// Helper function to returns ConfigMetadata with the provided class type and name and cast to underlying config type.
	template <typename TConfigVertexMetadata = FMetaSoundFrontendDocumentConfigurationVertexMetadata>
	TConfigVertexMetadata* FindMetadata(const FGuid& NodeID)
	{
		if (TInstancedStruct<FMetaSoundFrontendDocumentConfigurationVertexMetadata>* Entry = ConfigMetadata.Find(NodeID))
		{
			return Entry->GetMutablePtr<TConfigVertexMetadata>();
		}

		return nullptr;
	}

	// Helper function to returns ConfigMetadata with the provided class type and name and cast to underlying config type.
	template <typename TConfigVertexMetadata = FMetaSoundFrontendDocumentConfigurationVertexMetadata>
	const TConfigVertexMetadata* FindConstMetadata(const FGuid& NodeID) const
	{
		if (const TInstancedStruct<FMetaSoundFrontendDocumentConfigurationVertexMetadata>* Entry = ConfigMetadata.Find(NodeID))
		{
			return Entry->GetPtr<TConfigVertexMetadata>();
		}

		return nullptr;
	}

#if WITH_EDITOR
	UE_EXPERIMENTAL(5.8, "Document Configuration is in active development and subject to change")
	virtual bool IsCustomTabEnabled() const { return true; }

	UE_EXPERIMENTAL(5.8, "Document Configuration is in active development and subject to change")
	virtual bool IsGraphEditorVisible() const { return false; }

	UE_EXPERIMENTAL(5.8, "Document Configuration is in active development and subject to change")
	virtual bool IsInterfaceEditingEnabled() const { return false; }

	UE_EXPERIMENTAL(5.8, "Document Configuration is in active development and subject to change")
	virtual bool IsMemberEditingEnabled() const { return false; }

	UE_EXPERIMENTAL(5.8, "Document Configuration is in active development and subject to change")
	virtual bool IsPageEditingEnabled() const { return false; }

	UE_EXPERIMENTAL(5.8, "Document Configuration is in active development and subject to change")
	UE_API virtual void OnPropertyChanged(const FPropertyChangedEvent& InEvent, FMetaSoundFrontendDocumentBuilder& OutBuilder);
#endif // WITH_EDITOR

	// Removes ConfigMetadata with the provided NodeID. Returns if Metadata was found and removed or not.
	UE_EXPERIMENTAL(5.8, "Document Configuration is in active development and subject to change")
	UE_API bool RemoveMetadata(const FGuid& NodeID);

protected:
	UE_EXPERIMENTAL(5.8, "Document Configuration is in active development and subject to change")
	UE_API virtual TInstancedStruct<FMetaSoundFrontendDocumentConfigurationVertexMetadata> ConstructVertexMetadata(const FMetaSoundFrontendDocumentBuilder& Builder, const FGuid& NodeID) const;

private:
	UPROPERTY()
	TMap<FGuid, TInstancedStruct<FMetaSoundFrontendDocumentConfigurationVertexMetadata>> ConfigMetadata;
};
#undef UE_API
