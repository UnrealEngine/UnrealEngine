// Copyright Epic Games, Inc. All Rights Reserved.

#include "Modules/ModuleManager.h"

#include "Graph/MovieGraphMP4EncoderNode.h"
#include "Graph/MovieGraphMP4EncoderNodeCustomization.h"

class FMovieRenderPipelineMP4EncoderModule : public IModuleInterface
{
public:
	/*~ Begin IModuleInterface interface */
	virtual void StartupModule() override;
	virtual void ShutdownModule() override;
	/*~ End IModuleInterface interface */
};

IMPLEMENT_MODULE(FMovieRenderPipelineMP4EncoderModule, MovieRenderPipelineMP4Encoder)

void FMovieRenderPipelineMP4EncoderModule::StartupModule()
{
#if WITH_EDITOR
	FPropertyEditorModule& PropertyModule = FModuleManager::LoadModuleChecked<FPropertyEditorModule>("PropertyEditor");
	PropertyModule.RegisterCustomClassLayout(UMovieGraphMP4EncoderNode::StaticClass()->GetFName(), FOnGetDetailCustomizationInstance::CreateStatic(&FMovieGraphMP4EncoderNodeNodeCustomization::MakeInstance));
#endif	// WITH_EDITOR
}

void FMovieRenderPipelineMP4EncoderModule::ShutdownModule()
{
#if WITH_EDITOR
	// Unregister details customization
	if (FPropertyEditorModule* PropertyModule = FModuleManager::GetModulePtr<FPropertyEditorModule>("PropertyEditor"))
	{
		PropertyModule->UnregisterCustomClassLayout(UMovieGraphMP4EncoderNode::StaticClass()->GetFName());
	}
#endif	// WITH_EDITOR
}