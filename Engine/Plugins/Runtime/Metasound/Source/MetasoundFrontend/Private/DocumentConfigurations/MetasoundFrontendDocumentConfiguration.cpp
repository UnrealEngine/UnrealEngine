// Copyright Epic Games, Inc. All Rights Reserved.

#include "DocumentConfigurations/MetasoundFrontendDocumentConfiguration.h"

#include "MetasoundDocumentInterface.h"
#include "MetasoundFrontendDocument.h"
#include "MetasoundFrontendDocumentBuilder.h"
#include "MetasoundFrontendDocumentBuilderRegistry.h"
#include "MetasoundFrontendSearchEngine.h"


#define LOCTEXT_NAMESPACE "MetaSound"

bool FMetaSoundFrontendDocumentConfiguration::ConfigureDocument(FMetaSoundFrontendDocumentBuilder& OutBuilder)
{
	using namespace Metasound::Frontend;

	TSharedRef<FDocumentModifyDelegates> ModifyDelegates = MakeShared<FDocumentModifyDelegates>(OutBuilder.GetDocumentDelegates());
	OutBuilder.ClearDocument(ModifyDelegates);

#if WITH_EDITORONLY_DATA
	OutBuilder.SetIsGraphEditable(false);
#endif // WITH_EDITORONLY_DATA

	// Add required interfaces, but disable editing to ensure document maintains valid state
	// (ex. MetaSound sources need  the source interface to properly initialize a null-rendering
	// MetaSound generator.)
	TArray<FMetasoundFrontendVersion> InitVersions = ISearchEngine::Get().FindUClassDefaultInterfaceVersions(OutBuilder.GetBuilderClassPath());
	FModifyInterfaceOptions Options({ }, MoveTemp(InitVersions));
	OutBuilder.ModifyInterfaces(MoveTemp(Options));

	return true;
}

#if WITH_EDITOR
Metasound::Frontend::FOnConfigPropertyChangedDelegate& FMetaSoundFrontendDocumentConfiguration::GetPropertyChangedDelegate() const
{
	return PropertyChangedDelegate;
}

const FMetaSoundFrontendDocumentConfiguration::FEditorOptions& FMetaSoundFrontendDocumentConfiguration::FEditorOptions::GetDefaultOptions()
{
	static const FEditorOptions Default;
	return Default;
}

const FMetaSoundFrontendDocumentConfiguration::FEditorOptions& FMetaSoundFrontendDocumentConfiguration::GetEditorOptions() const
{
	return FEditorOptions::GetDefaultOptions();
}

EDataValidationResult FMetaSoundFrontendDocumentConfiguration::IsDataValid(const FMetaSoundFrontendDocumentBuilder& Builder, FDataValidationContext& InOutContext) const
{
	return EDataValidationResult::Valid;
}

void FMetaSoundFrontendDocumentConfiguration::OnAssetInitialized(TArray<UObject*> SelectedObjects, FMetaSoundFrontendDocumentBuilder& OutBuilder)
{
}

void FMetaSoundFrontendDocumentConfiguration::OnPropertyChanged(const FPropertyChangedEvent& InEvent, FMetaSoundFrontendDocumentBuilder& OutBuilder)
{
	PropertyChangedDelegate.Broadcast(InEvent);
}
#endif // WITH_EDITOR
#undef LOCTEXT_NAMESPACE
