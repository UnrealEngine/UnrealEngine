// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "LocalizationStepRegistry.h"

#include "LocalizationStepPortableObject.h"
#include "LocalizationStepTextLocalizationReport.h"
#include "LocalizationStepTextLocalizationResource.h"

namespace UE::Localization::Pipeline
{

namespace Private
{
	/** The CommandletClass values localization configs have always used, with the "Commandlet" suffix those configs
	 * leave implicit, so a name reaching a host resolver is one it can look up. */
	static const FName PortableObjectStepName = TEXT("InternationalizationExportCommandlet");
	static const FName TextLocalizationResourceStepName = TEXT("GenerateTextLocalizationResourceCommandlet");
	static const FName TextLocalizationReportStepName = TEXT("GenerateTextLocalizationReportCommandlet");

	// Named for its registry rather than just "HostResolver": the vendor registry has one too, and a
	// unity build puts both in one translation unit where two statics of that name collide.
	static TFunction<TUniquePtr<IStep>(FName)> StepHostResolver;
}

TUniquePtr<IStep> FStepRegistry::Create(const FName CommandletClassName)
{
	if (CommandletClassName == Private::PortableObjectStepName)
	{
		return MakeUnique<FPortableObjectStep>();
	}
	if (CommandletClassName == Private::TextLocalizationResourceStepName)
	{
		return MakeUnique<FTextLocalizationResourceStep>();
	}
	if (CommandletClassName == Private::TextLocalizationReportStepName)
	{
		return MakeUnique<FTextLocalizationReportStep>();
	}

	// Anything else - the gather steps, and whatever a project has added - only exists when a host can
	// supply it. A headless run deliberately gets nothing back rather than quietly skipping the step.
	if (Private::StepHostResolver)
	{
		return Private::StepHostResolver(CommandletClassName);
	}

	return nullptr;
}

bool FStepRegistry::CanCreate(const FName CommandletClassName)
{
	return Create(CommandletClassName).IsValid();
}

TFunction<TUniquePtr<IStep>(FName)> FStepRegistry::SetHostResolver(TFunction<TUniquePtr<IStep>(FName)> InResolver)
{
	TFunction<TUniquePtr<IStep>(FName)> PreviousResolver = MoveTemp(Private::StepHostResolver);
	Private::StepHostResolver = MoveTemp(InResolver);
	return PreviousResolver;
}

}
