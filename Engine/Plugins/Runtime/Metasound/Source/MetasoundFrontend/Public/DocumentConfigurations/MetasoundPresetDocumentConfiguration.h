// Copyright Epic Games, Inc. All Rights Reserved.
#pragma once

#include "MetasoundDocumentInterface.h"
#include "MetasoundFrontendDocumentConfiguration.h"
#include "UObject/NameTypes.h"

#include "MetasoundPresetDocumentConfiguration.generated.h"

#define UE_API METASOUNDFRONTEND_API

// Forward Declarations
class UMetaSoundFrontendMemberMetadata;
enum class EMetasoundFrontendClassType : uint8;


USTRUCT(BlueprintType, DisplayName = "Preset")
struct FMetaSoundFrontendPresetDocumentConfiguration : public FMetaSoundFrontendDocumentConfiguration
{
	GENERATED_BODY()

	virtual ~FMetaSoundFrontendPresetDocumentConfiguration() = default;

#if WITH_EDITORONLY_DATA
	UE_EXPERIMENTAL(5.8, "Document Configuration is in active development and subject to change")
	UE_API virtual bool ConfigureDocument(FMetaSoundFrontendDocumentBuilder& OutBuilder, bool bLogFailure) override;
#endif // WITH_EDITORONLY_DATA

#if WITH_EDITOR
	UE_EXPERIMENTAL(5.8, "Document Configuration is in active development and subject to change")
	UE_API virtual bool IsMemberEditingEnabled() const override { return true; }

	UE_EXPERIMENTAL(5.8, "Document Configuration is in active development and subject to change")
	UE_API virtual bool IsGraphEditorVisible() const override { return true; }

	UE_EXPERIMENTAL(5.8, "Document Configuration is in active development and subject to change")
	UE_API virtual void OnPropertyChanged(const FPropertyChangedEvent& InEvent, FMetaSoundFrontendDocumentBuilder& OutBuilder) override;
#endif // WITH_EDITOR

protected:
	UE_EXPERIMENTAL(5.8, "Document Configuration is in active development and subject to change")
	UE_API virtual TInstancedStruct<FMetaSoundFrontendDocumentConfigurationVertexMetadata> ConstructVertexMetadata(const FMetaSoundFrontendDocumentBuilder& Builder, const FGuid& NodeID) const override;

public:
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Preset Options")
	TScriptInterface<IMetaSoundDocumentInterface> Parent;
};

USTRUCT()
struct FMetaSoundPresetVertexMetadata : public FMetaSoundFrontendDocumentConfigurationVertexMetadata
{
	GENERATED_BODY()

	virtual ~FMetaSoundPresetVertexMetadata() = default;

	UE_API virtual void OnDefaultReset(const FMetaSoundFrontendDocumentBuilder& Builder) override;
	UE_API virtual void OnDefaultUpdated(const FMetaSoundFrontendDocumentBuilder& Builder) override;

	UPROPERTY()
	bool bInheritsDefault = true;
};
#undef UE_API