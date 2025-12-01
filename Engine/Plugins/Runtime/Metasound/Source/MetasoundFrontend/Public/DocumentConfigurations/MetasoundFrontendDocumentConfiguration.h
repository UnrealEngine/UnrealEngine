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


// Configuration of a MetaSound, used to define procedural behavior when making modifications
// to a MetaSound prior to serialization. Configurations enable MetaSounds to be procedurally
// generated at edit and cook-time to adhere to a specific design or topology anytime a given
// configuration or its respective properties are changed, enabling faster and more accurate
// iteration where fully-customized MetaSound edit behavior is not desired.
USTRUCT(BlueprintType, meta = (Hidden))
struct FMetaSoundFrontendDocumentConfiguration
{
	GENERATED_BODY()

	virtual ~FMetaSoundFrontendDocumentConfiguration() = default;

	// Executes document configuration. Returns true if document configuration was successful, false if not.
	UE_INTERNAL UE_API virtual bool ConfigureDocument(FMetaSoundFrontendDocumentBuilder& OutBuilder, bool bLogFailure);

#if WITH_EDITOR
	// Asset class types this configuration supports as a selection (passed on initial creation) when user
	// creates a configured MetaSound from an action (eg. right-click action in the Content Browser right-click
	// menu). Defaults to all MetaSound asset types (eg. Source & Patch) if unset.
	UE_EXPERIMENTAL(5.8, "Document Configuration is in active development and subject to change")
	UE_API virtual TArray<const UClass*> GetSupportedAssetActionClasses() const;

	// MetaSound asset types this configuration can be set to when user creates a configured MetaSound
	// from an action (eg. right-click action in the Content Browser right-click menu). Defaults to
	// all MetaSound asset types (eg. Source & Patch) if unset.
	UE_EXPERIMENTAL(5.8, "Document Configuration is in active development and subject to change")
	UE_API virtual TArray<const UClass*> GetSupportedMetaSoundClasses() const;

	UE_EXPERIMENTAL(5.8, "Document Configuration is in active development and subject to change")
	UE_API virtual FText GetToolTip() const;

	UE_EXPERIMENTAL(5.8, "Document Configuration is in active development and subject to change")
	virtual bool IsCustomTabEnabled() const { return true; }

	UE_EXPERIMENTAL(5.8, "Document Configuration is in active development and subject to change")
	virtual bool IsGraphEditorVisible() const { return false; }

	UE_EXPERIMENTAL(5.8, "Document Configuration is in active development and subject to change")
	virtual bool IsInterfaceEditingEnabled() const { return false; }

	UE_EXPERIMENTAL(5.8, "Document Configuration is in active development and subject to change")
	virtual bool IsMemberEditingEnabled() const { return false; }

	UE_EXPERIMENTAL(5.8, "Document Configuration is in active development and subject to change")
	virtual bool IsPageGraphEditingEnabled() const { return false; }

	UE_EXPERIMENTAL(5.8, "Document Configuration is in active development and subject to change")
	virtual void OnAssetInitialized(TArray<UObject*> SelectedObjects, FMetaSoundFrontendDocumentBuilder& OutBuilder) { }

	UE_EXPERIMENTAL(5.8, "Document Configuration is in active development and subject to change")
	UE_API virtual void OnPropertyChanged(const FPropertyChangedEvent& InEvent, FMetaSoundFrontendDocumentBuilder& OutBuilder);
#endif // WITH_EDITOR
};

// Convenience, less verbose aliases
namespace Metasound::Frontend
{
	using FDocumentConfiguration = FMetaSoundFrontendDocumentConfiguration;
} // namespace Metasound::Frontend;

#undef UE_API
