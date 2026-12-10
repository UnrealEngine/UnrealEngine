// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "DocumentTemplates/MetasoundFrontendDocumentTemplate.h"
#include "MetasoundDocumentInterface.h"
#include "Sound/SoundWave.h"
#include "UObject/ObjectPtr.h"

#include "SubtitledDialogueTemplate.generated.h"

#define UE_API SUBTITLESANDCLOSEDCAPTIONS_API

/*
*	Builds a one-shot MetaSound Source that plays a single wave and reports it for subtitling.
*
*	Declaring "UE.Subtitles" by hand also means wiring three Wave Player outputs to it; this does both, so a
*	dialogue MetaSound made from the template needs no graph work.
*/
USTRUCT(BlueprintType, meta = (Hidden, DisplayName = "Subtitled Dialogue"))
struct FMetaSoundSubtitledDialogueTemplate : public FMetaSoundFrontendDocumentTemplate
{
	GENERATED_BODY()

	virtual ~FMetaSoundSubtitledDialogueTemplate() = default;

#if WITH_EDITORONLY_DATA
	UE_INTERNAL UE_API virtual bool ConfigureDocument(FMetaSoundFrontendDocumentBuilder& OutBuilder) override;
#endif // WITH_EDITORONLY_DATA

#if WITH_EDITOR
	UE_EXPERIMENTAL(5.8, "MetaSound Templates are in active development and subject to change")
	UE_API virtual const FMetaSoundFrontendDocumentTemplate::FEditorOptions& GetEditorOptions() const override;

	UE_EXPERIMENTAL(5.8, "MetaSound Templates are in active development and subject to change")
	UE_API virtual void OnAssetInitialized(TArray<UObject*> SelectedObjects, FMetaSoundFrontendDocumentBuilder& OutBuilder) override;
#endif // WITH_EDITOR

protected:
	// The dialogue wave to play. Its subtitles, if it has any, are displayed while it is audible.
	UPROPERTY(EditAnywhere, BlueprintReadOnly, meta = (Category = "Subtitled Dialogue", DisallowedClasses = "/Script/MetasoundEngine.MetaSoundSource, /Script/Engine.SoundSourceBus"))
	TObjectPtr<USoundWave> Sound;
};

#undef UE_API
