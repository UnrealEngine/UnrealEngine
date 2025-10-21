// Copyright Epic Games, Inc. All Rights Reserved.
#include "DocumentConfigurations/MetasoundPresetDocumentConfiguration.h"

#include "MetasoundDocumentInterface.h"
#include "MetasoundFrontendDocument.h"
#include "MetasoundFrontendDocumentBuilder.h"
#include "MetasoundFrontendDocumentBuilderRegistry.h"


#define LOCTEXT_NAMESPACE "MetaSound"

namespace PresetDocConfigPrivate
{
	bool IsInputNode(const FMetaSoundFrontendDocumentBuilder& Builder, const FGuid& NodeID)
	{
		if (const FMetasoundFrontendNode* Node = Builder.FindNode(NodeID))
		{
			if (const FMetasoundFrontendClass* Class = Builder.FindDependency(Node->ClassID))
			{
				return Class->Metadata.GetType() == EMetasoundFrontendClassType::Input;
			}
		}

		return false;
	}
} // namespace PresetDocConfigPrivate

#if WITH_EDITORONLY_DATA
bool FMetaSoundFrontendPresetDocumentConfiguration::ConfigureDocument(FMetaSoundFrontendDocumentBuilder& OutBuilder, bool bLogFailure)
{
	using namespace Metasound::Frontend;

	if (UObject* RefObject = Parent.GetObject())
	{
		if (RefObject->IsA(&OutBuilder.GetConstDocumentInterfaceChecked().GetBaseMetaSoundUClass()))
		{
			const FMetaSoundFrontendDocumentBuilder& ParentBuilder = IDocumentBuilderRegistry::GetChecked().FindOrBeginBuilding(Parent);

			// Ensure the referenced node is registered as it must be accessible for the following call to rebuild transform
			// In the future, this should not be necessary as all data required for rebuild should be accessed straight from
			// supplied referenced builder (registration should only be necessary prior to preset execution).
			ParentBuilder.GetMetasoundAsset().UpdateAndRegisterForExecution(FMetaSoundAssetRegistrationOptions { });

			OutBuilder.SetIsGraphEditable(false);

			// Apply root graph transform
			FRebuildPresetRootGraph RebuildPresetRootGraph(ParentBuilder);
			return RebuildPresetRootGraph.Transform(OutBuilder);
		}
		else
		{
			if (bLogFailure)
			{
				UE_LOG(LogMetaSound, Error, TEXT("The referenced node type must match the base MetaSound class when converting builder '%s' to a preset (ex. source preset must reference another source)"), *OutBuilder.GetDebugName());
			}
		}
	}
	else if (bLogFailure)
	{
		UE_LOG(LogMetaSound, Error, TEXT("Preset '%s' generation failed: Referenced class not set."), *OutBuilder.GetDebugName());
	}

	return false;
}
#endif // WITH_EDITORONLY_DATA

TInstancedStruct<FMetaSoundFrontendDocumentConfigurationVertexMetadata> FMetaSoundFrontendPresetDocumentConfiguration::ConstructVertexMetadata(const FMetaSoundFrontendDocumentBuilder& Builder, const FGuid& NodeID) const
{
	// Presets only need ConfigVertexMetadata for inputs, so don't construct otherwise
	if (PresetDocConfigPrivate::IsInputNode(Builder, NodeID))
	{
		return TInstancedStruct<FMetaSoundPresetVertexMetadata>::Make();
	}

	return { };
}

#if WITH_EDITOR
void FMetaSoundFrontendPresetDocumentConfiguration::OnPropertyChanged(const FPropertyChangedEvent& InEvent, FMetaSoundFrontendDocumentBuilder& OutBuilder)
{
	ConfigureDocument(OutBuilder, false);
}
#endif // WITH_EDITOR

void FMetaSoundPresetVertexMetadata::OnDefaultReset(const FMetaSoundFrontendDocumentBuilder& Builder)
{
	bInheritsDefault = true;
}

void FMetaSoundPresetVertexMetadata::OnDefaultUpdated(const FMetaSoundFrontendDocumentBuilder& Builder)
{
	bInheritsDefault = false;
}
#undef LOCTEXT_NAMESPACE
