// Copyright Epic Games, Inc. All Rights Reserved.
#pragma once

#include "MetasoundDocumentInterface.h"
#include "MetasoundFrontendDocument.h"
#include "MetasoundFrontendDocumentVertexConfiguration.h"
#include "UObject/NameTypes.h"

#include "MetasoundFrontendPresetDocumentConfiguration.generated.h"

#define UE_API METASOUNDFRONTEND_API

// Forward Declarations
class UMetaSoundFrontendMemberMetadata;
enum class EMetasoundFrontendClassType : uint8;


USTRUCT(BlueprintType, DisplayName = "Preset")
struct FMetaSoundFrontendPresetDocumentConfiguration final : public FMetaSoundFrontendDocumentVertexConfiguration
{
	GENERATED_BODY()

	virtual ~FMetaSoundFrontendPresetDocumentConfiguration() = default;

#if WITH_EDITORONLY_DATA
	UE_INTERNAL UE_API virtual bool ConfigureDocument(FMetaSoundFrontendDocumentBuilder& OutBuilder, bool bLogFailure) override;
#endif // WITH_EDITORONLY_DATA

#if WITH_EDITOR
	UE_EXPERIMENTAL(5.8, "Document Configuration is in active development and subject to change")
	virtual TArray<const UClass*> GetSupportedAssetActionClasses() const override;

	UE_EXPERIMENTAL(5.8, "Document Configuration is in active development and subject to change")
	virtual bool IsMemberEditingEnabled() const override { return true; }

	UE_EXPERIMENTAL(5.8, "Document Configuration is in active development and subject to change")
	virtual bool IsGraphEditorVisible() const override { return true; }

	UE_EXPERIMENTAL(5.8, "Document Configuration is in active development and subject to change")
	virtual void OnAssetInitialized(TArray<UObject*> SelectedObjects, FMetaSoundFrontendDocumentBuilder& OutBuilder) override;

	UE_EXPERIMENTAL(5.8, "Document Configuration is in active development and subject to change")
	UE_API virtual void OnPropertyChanged(const FPropertyChangedEvent& InEvent, FMetaSoundFrontendDocumentBuilder& OutBuilder) override;
#endif // WITH_EDITOR

protected:
	UE_INTERNAL UE_API virtual TInstancedStruct<FMetaSoundFrontendDocumentConfigurationVertexMetadata> ConstructVertexMetadata(const FMetaSoundFrontendDocumentBuilder& Builder, const FMetasoundFrontendClassVertex& InVertex) const override;

public:
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Preset Options")
	TScriptInterface<IMetaSoundDocumentInterface> Parent;
};

USTRUCT(BlueprintType)
struct FMetaSoundFrontendPresetConfigurationVertexMetadata : public FMetaSoundFrontendDocumentConfigurationVertexMetadata
{
	GENERATED_BODY()

	virtual ~FMetaSoundFrontendPresetConfigurationVertexMetadata() = default;

#if WITH_EDITOR
	virtual bool IsDefaultEditable() const override;
#endif // WITH_EDITOR

	virtual void OnDefaultReset(const FMetaSoundFrontendDocumentBuilder& Builder, const FMetasoundFrontendClassVertex& InVertex) override;
	virtual void OnDefaultUpdated(const FMetaSoundFrontendDocumentBuilder& Builder, const FMetasoundFrontendClassVertex& InVertex) override;

	// Enables overriding the input's inherited default value otherwise provided by the parent graph.
	// Setting to true disables the configuration utilizing the input's default value if updated on the parent asset.
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = PresetOptions)
	bool bOverrideInheritedDefault = false;
};

namespace Metasound::Frontend
{
	using FPresetDocumentConfiguration = FMetaSoundFrontendPresetDocumentConfiguration;
	using FPresetVertexMetadata = FMetaSoundFrontendPresetConfigurationVertexMetadata;
} // namespace Metasound::Frontend;
#undef UE_API