// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Containers/UnrealString.h"
#include "Kismet/KismetSystemLibrary.h"
#include "Misc/Guid.h"

namespace UE::Niagara::EditApi
{
	/** A script exception, which Python raises and a tool call reports as its error. Returns a default value to return with it. */
	template<typename TValue>
	TValue RaiseError(const FString& Error)
	{
		UKismetSystemLibrary::RaiseScriptError(Error);
		return TValue();
	}

	/** Hyphenated, as tool schemas require, so an id copied from a message can be passed straight back. */
	inline FString FormatId(const FGuid& Id)
	{
		return Id.ToString(EGuidFormats::DigitsWithHyphens);
	}
}
