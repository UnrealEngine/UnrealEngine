// Copyright Epic Games, Inc. All Rights Reserved.

#include "Modules/ModuleInterface.h"
#include "Templates/SharedPointer.h"
#include "CustomLaunchUIModule.h"
#include "Globals/GlobalsLaunchExtension.h"
#include "Insights/InsightsLaunchExtension.h"

class FCommonLaunchExtensionsModule : public IModuleInterface
{
public:

	virtual void StartupModule() override
	{
		Globals = MakeShared<FGlobalsLaunchExtension>();
		Insights = MakeShared<FInsightsLaunchExtension>();

		ICustomLaunchUIModule::Get().RegisterExtension(Globals.ToSharedRef());
		ICustomLaunchUIModule::Get().RegisterExtension(Insights.ToSharedRef());
	}

	virtual void ShutdownModule() override
	{
		if (ICustomLaunchUIModule* CustomLaunchUI = ICustomLaunchUIModule::TryGet())
		{
			CustomLaunchUI->UnregisterExtension(Globals.ToSharedRef());
			CustomLaunchUI->UnregisterExtension(Insights.ToSharedRef());
		}

		Globals.Reset();
		Insights.Reset();
	}

private:
	TSharedPtr<FGlobalsLaunchExtension> Globals;
	TSharedPtr<FInsightsLaunchExtension> Insights;

};


IMPLEMENT_MODULE(FCommonLaunchExtensionsModule, CommonLaunchExtensions);

