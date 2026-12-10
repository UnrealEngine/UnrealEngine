// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "SubsonicEventCollectionEditorSubsystem.h"

#include "SubsonicEventCollection.h"
#include "SubsonicEventCollectionEditorSubsystemPrivate.h"
#include "SubsonicEventCollectionObjects.h"
#include "SubsonicValidation.h"

namespace UE::Subsonic::EventCollectionEditorSubsystemValidationPrivate
{
	ESubsonicValidationSeverity ToScriptSeverity(Core::Validation::ESeverity Severity)
	{
		switch (Severity)
		{
			case Core::Validation::ESeverity::Info:
				return ESubsonicValidationSeverity::Info;
			case Core::Validation::ESeverity::Warning:
				return ESubsonicValidationSeverity::Warning;
			case Core::Validation::ESeverity::Error:
				return ESubsonicValidationSeverity::Error;
		}
		return ESubsonicValidationSeverity::Warning;
	}

	// "event 'Play' action 0: " for a finding on an action, "event 'Play': " for one on an event, else empty.
	FString DescribeLocation(const FSubsonicValidationFinding& Finding)
	{
		if (Finding.EventName.IsNone())
		{
			return FString();
		}

		if (Finding.ActionIndex == INDEX_NONE)
		{
			return FString::Printf(TEXT("event '%s': "), *Finding.EventName.ToString());
		}
		return FString::Printf(TEXT("event '%s' action %d: "), *Finding.EventName.ToString(), Finding.ActionIndex);
	}
} // namespace UE::Subsonic::EventCollectionEditorSubsystemValidationPrivate

namespace UE::Subsonic
{
	TArray<FSubsonicValidationFinding> USubsonicEventCollectionEditorSubsystem::ValidateEventCollection(USubsonicEventCollection* Collection, bool bRaiseOnError)
	{
		using namespace EventCollectionEditorSubsystemPrivate;
		using namespace EventCollectionEditorSubsystemValidationPrivate;

		TArray<FSubsonicValidationFinding> Findings;
		if (!ValidateCollection(TEXT("ValidateEventCollection"), Collection, EAssetAccess::Read))
		{
			return Findings;
		}

		// The full pass, inheritance checks included.
		Core::Validation::FPassContext PassContext;
		PassContext.bCheckInheritance = true;
		TArray<Core::Validation::FSubsonicDataValidationContext> Contexts;
		Core::Validation::ValidateDefinition(Collection->GetDefinition(), PassContext, Contexts);

		TArray<FString> ErrorMessages;
		for (const Core::Validation::FSubsonicDataValidationContext& Context : Contexts)
		{
			FSubsonicValidationFinding& Finding = Findings.AddDefaulted_GetRef();
			Finding.Severity = ToScriptSeverity(Context.Severity);
			Finding.Message = Context.Message;
			Finding.EventName = Context.EventName;
			Finding.ActionIndex = Context.ActionIndex;
			Finding.ParameterName = Context.ParameterName;
			Finding.ProducerId = Context.ProducerId;

			if (Finding.Severity == ESubsonicValidationSeverity::Error)
			{
				ErrorMessages.Add(DescribeLocation(Finding) + Context.Message.ToString());
			}
		}

		if (bRaiseOnError && !ErrorMessages.IsEmpty())
		{
			RaiseError(TEXT("ValidateEventCollection"), FString::Printf(TEXT("'%s' has %d validation error(s): %s; call with bRaiseOnError False to read every finding"),
				*ToDisplayPath(Collection), ErrorMessages.Num(), *FString::Join(ErrorMessages, TEXT(" | "))));
		}
		return Findings;
	}
} // namespace UE::Subsonic
