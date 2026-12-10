// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.
#include "MetasoundFactory.h"

#include "DocumentTemplates/MetasoundFrontendPresetTemplate.h"
#include "DocumentTemplates/MetasoundFrontendDocumentTemplate.h"
#include "Metasound.h"
#include "MetasoundEditorGraph.h"
#include "MetasoundEditorGraphBuilder.h"
#include "MetasoundEditorGraphSchema.h"
#include "MetasoundEditorModule.h"
#include "MetasoundEditorSubsystem.h"
#include "MetasoundFrontendDocumentBuilder.h"
#include "MetasoundFrontendTransform.h"
#include "MetasoundSource.h"
#include "UObject/Package.h"
#include "UObject/ScriptInterface.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(MetasoundFactory)


UMetaSoundBaseFactory::UMetaSoundBaseFactory(const FObjectInitializer& ObjectInitializer)
	: Super(ObjectInitializer)
{
	bCreateNew = true;
	bEditorImport = false;
	bEditAfterNew = true;
}

UMetaSoundFactory::UMetaSoundFactory(const FObjectInitializer& ObjectInitializer)
	: Super(ObjectInitializer)
{
	SupportedClass = UMetaSoundPatch::StaticClass();
}

UObject* UMetaSoundFactory::FactoryCreateNew(UClass* InClass, UObject* InParent, FName InName, EObjectFlags InFlags, UObject* InContext, FFeedbackContext* InFeedbackContext)
{
	using namespace Metasound::Editor;

	UMetaSoundPatch* NewPatch = NewObject<UMetaSoundPatch>(InParent, InName, InFlags);
	check(NewPatch);

	// Every new MetaSound starts Private regardless of the project's generic
	// ShouldCreateAssetsAsExternallyReferenceableForPath policy (which defaults to true with no
	// override installed, e.g. outside a Fortnite/Valkyrie-managed plugin), so the Metaverse
	// Compliance lock's read of the raw access specifier is trustworthy from the moment of creation.
	NewPatch->GetPackage()->SetAssetAccessSpecifier(EAssetAccessSpecifier::Private);

	UMetaSoundEditorSubsystem::GetChecked().InitAsset(*NewPatch, UMetaSoundEditorSubsystem::FInitAssetArgs
	{
		.Template = Template,
		.SelectedObjects = SelectedObjects
	});

	FGraphBuilder::RegisterGraphWithFrontend(*NewPatch);
	return NewPatch;
}

UMetaSoundSourceFactory::UMetaSoundSourceFactory(const FObjectInitializer& ObjectInitializer)
	: Super(ObjectInitializer)
{
	SupportedClass = UMetaSoundSource::StaticClass();
}

UObject* UMetaSoundSourceFactory::FactoryCreateNew(UClass* InClass, UObject* InParent, FName InName, EObjectFlags InFlags, UObject* InContext, FFeedbackContext* InFeedbackContext)
{
	using namespace Metasound::Editor;

	UMetaSoundSource* NewSource = NewObject<UMetaSoundSource>(InParent, InName, InFlags);
	check(NewSource);

	// See UMetaSoundFactory::FactoryCreateNew: every new MetaSound starts Private regardless of the
	// project's generic asset-creation policy.
	NewSource->GetPackage()->SetAssetAccessSpecifier(EAssetAccessSpecifier::Private);

	UMetaSoundEditorSubsystem::GetChecked().InitAsset(*NewSource, UMetaSoundEditorSubsystem::FInitAssetArgs
	{
		.Template = Template,
		.SelectedObjects = SelectedObjects
	});


	const IMetasoundEditorModule& MetaSoundEditorModule = FModuleManager::GetModuleChecked<IMetasoundEditorModule>(IMetasoundEditorModule::ModuleName);
	if (MetaSoundEditorModule.IsRestrictedMode())
	{
		if (const FMetaSoundFrontendPresetTemplate* PresetTemplate = Template.GetPtr<FMetaSoundFrontendPresetTemplate>())
		{
			if (const USoundWave* ParentWave = Cast<const USoundWave>(PresetTemplate->Parent.GetObject()))
			{
				UMetaSoundEditorSubsystem::GetChecked().SetSoundWaveSettingsFromTemplate(*NewSource, *ParentWave);
			}
		}
	}

	NewSource->ConformObjectToDocument();
	FGraphBuilder::RegisterGraphWithFrontend(*NewSource);
	return NewSource;
}

