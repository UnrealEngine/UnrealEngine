// Copyright Epic Games, Inc. All Rights Reserved.

#include "GenericCaptureSourceModule.h"

#include "CaptureSourceFrameworkModule.h"

#include "Archive/GenericArchiveCaptureSourceFactory.h"
#include "Live/GenericCPSCaptureSourceFactory.h"

#include "Widgets/SArchiveCreationPanel.h"
#include "Widgets/SConnectionCreationPanel.h"

template<typename FactoryType, typename WidgetType>
static void RegisterFactory(UE::CaptureManager::FCaptureSourceFrameworkModule& CaptureSourceFrameworkModule)
{
	using namespace UE::CaptureManager;

	TUniquePtr<FactoryType> Factory = MakeUnique<FactoryType>();
	const FString FactoryId = Factory->GetCaptureSourceFactoryId();

	// Override the built-in (dynamically generated) user interface, so that we have a little more control over the creation panels
	CaptureSourceFrameworkModule.GetCustomization().RegisterCaptureSourceCustomization(
		FactoryId,
		FCaptureSourceDetailsCustomization::FCaptureSourceWidgetCreator::CreateLambda(
			[FactoryId]
			(
				[[maybe_unused]] const FCaptureSourceDescriptor& InCaptureSourceDescriptor,
				[[maybe_unused]] FOnCaptureSourceConfigured InCaptureSourceConfigured
			)
			{
				TSharedPtr<SWidget> Widget = SNew(WidgetType)
					.FactoryId(FactoryId)
					.OnSourceConfigured(MoveTemp(InCaptureSourceConfigured));
				return Widget;
			}
		)
	);

	CaptureSourceFrameworkModule.GetCaptureSourceManager().RegisterCaptureSourceFactory(MoveTemp(Factory));
}

void FGenericCaptureSourceModule::StartupModule()
{
	using namespace UE::CaptureManager;

	FCaptureSourceFrameworkModule& CaptureSourceFrameworkModule = FModuleManager::LoadModuleChecked<FCaptureSourceFrameworkModule>("CaptureSourceFramework");

	RegisterFactory<FGenericArchiveCaptureSourceFactory, SArchiveCreationPanel>(CaptureSourceFrameworkModule);
	RegisterFactory<FGenericCPSCaptureSourceFactory, SConnectionCreationPanel>(CaptureSourceFrameworkModule);
}

void FGenericCaptureSourceModule::ShutdownModule()
{
}

IMPLEMENT_MODULE(FGenericCaptureSourceModule, GenericCaptureSource)