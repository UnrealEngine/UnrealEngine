// Copyright Epic Games, Inc. All Rights Reserved.

#include "IVerseColorsModule.h"
#include "Modules/ModuleManager.h"
#include "VerseLogging.h"

#if WITH_ENGINE
	#include "MovieSceneTracksComponentTypes.h"
	#include "Colors/VerseColor.h"

namespace UE::MovieScene
{
	void ConvertOperationalProperty(const verse::color& In, FIntermediateColor& Out)
	{
		Out = FIntermediateColor(In.R, In.G, In.B, 1.f);
	}
	void ConvertOperationalProperty(const FIntermediateColor& In, verse::color& Out)
	{
		Out = verse::color{In.R, In.G, In.B};
	}
}
#endif

class FVerseColorsModule : public IVerseColorsModule
{
public:

	/** IModuleInterface implementation */
	virtual void StartupModule() override;
	virtual void ShutdownModule() override;
};

void FVerseColorsModule::StartupModule()
{
	VERSE_LOG(Verbose, TEXT("VerseColors: StartupModule"));

#if WITH_ENGINE
	UE::MovieScene::FMovieSceneTracksComponentTypes::Get()->Color.PropertyTraits.AddDynamicType(UE::MovieScene::TDynamicVariantTraits<verse::color, UE::MovieScene::FIntermediateColor>(StaticStruct<verse::color>()));
#endif
}

void FVerseColorsModule::ShutdownModule()
{
	VERSE_LOG(Verbose, TEXT("VerseColors: ShutdownModule"));
}

IVerseColorsModule& IVerseColorsModule::Get()
{
	IVerseColorsModule* VerseModule;
	UE_AUTORTFM_OPEN{ VerseModule = &FModuleManager::LoadModuleChecked<FVerseColorsModule>(TEXT("VerseColors")); };
	return *VerseModule;
}
	
IMPLEMENT_MODULE(FVerseColorsModule, VerseColors)
