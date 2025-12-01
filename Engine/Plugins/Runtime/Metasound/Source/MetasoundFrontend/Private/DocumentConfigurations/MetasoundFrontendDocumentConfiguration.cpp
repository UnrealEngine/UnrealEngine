// Copyright Epic Games, Inc. All Rights Reserved.

#include "DocumentConfigurations/MetasoundFrontendDocumentConfiguration.h"

#include "MetasoundDocumentInterface.h"
#include "MetasoundFrontendDocument.h"
#include "MetasoundFrontendDocumentBuilder.h"
#include "MetasoundFrontendDocumentBuilderRegistry.h"


#define LOCTEXT_NAMESPACE "MetaSound"

bool FMetaSoundFrontendDocumentConfiguration::ConfigureDocument(FMetaSoundFrontendDocumentBuilder& OutBuilder, bool bLogFailure)
{
#if WITH_EDITORONLY_DATA
	OutBuilder.SetIsGraphEditable(false);
#endif // WITH_EDITORONLY_DATA

	return true;
}

#if WITH_EDITOR
TArray<const UClass*> FMetaSoundFrontendDocumentConfiguration::GetSupportedAssetActionClasses() const
{
	return { };
}

TArray<const UClass*> FMetaSoundFrontendDocumentConfiguration::GetSupportedMetaSoundClasses() const
{
	return { };
}

FText FMetaSoundFrontendDocumentConfiguration::GetToolTip() const
{
	return { };
}

void FMetaSoundFrontendDocumentConfiguration::OnPropertyChanged(const FPropertyChangedEvent& InEvent, FMetaSoundFrontendDocumentBuilder& OutBuilder)
{
}
#endif // WITH_EDITOR
#undef LOCTEXT_NAMESPACE
