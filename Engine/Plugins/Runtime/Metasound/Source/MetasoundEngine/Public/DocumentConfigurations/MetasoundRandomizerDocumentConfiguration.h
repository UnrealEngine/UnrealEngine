// Copyright Epic Games, Inc. All Rights Reserved.
#pragma once

#include "MetasoundDocumentInterface.h"
#include "MetasoundFrontendDocumentConfiguration.h"
#include "Sound/SoundWave.h"
#include "UObject/ObjectPtr.h"

#include "MetasoundRandomizerDocumentConfiguration.generated.h"

#define UE_API METASOUNDENGINE_API

// Forward Declarations
class UMetaSoundFrontendMemberMetadata;
enum class EMetasoundFrontendClassType : uint8;


USTRUCT(BlueprintType, DisplayName = "Randomizer")
struct FMetaSoundRandomizerDocumentConfiguration : public FMetaSoundFrontendDocumentConfiguration
{
	GENERATED_BODY()

	virtual ~FMetaSoundRandomizerDocumentConfiguration() = default;

#if WITH_EDITORONLY_DATA
	UE_EXPERIMENTAL(5.8, "Document Configuration is in active development and subject to change")
	UE_API virtual bool ConfigureDocument(FMetaSoundFrontendDocumentBuilder& OutBuilder, bool bLogFailure) override;
#endif // WITH_EDITORONLY_DATA

#if WITH_EDITOR
	UE_EXPERIMENTAL(5.8, "Document Configuration is in active development and subject to change")
	UE_API virtual void OnPropertyChanged(const FPropertyChangedEvent& InEvent, FMetaSoundFrontendDocumentBuilder& OutBuilder) override;
#endif // WITH_EDITOR

public:
	UPROPERTY(EditAnywhere, BlueprintReadOnly, meta = (Category = "Randomizer Options"))
	bool bIsOneShot = false;

	UPROPERTY(EditAnywhere, BlueprintReadOnly, meta = (Category = "Randomizer Options"))
	TArray<TObjectPtr<USoundWave>> Sounds;
};
#undef UE_API