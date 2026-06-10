// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CoreTypes.h"
#include "VersePersona.h"
#include "VerseNativeModules.generated.h"

namespace verse
{
VMODULE(Verse = (name = "Persona"))
class VerseNative_Verse_org_Persona_module_impl : public UObject
{
	GENERATED_BODY()

public:
	UFUNCTION(Verse = (verse_callable, read_only, decides))
	static TOptional<verse::string> ToJson(verse::type __0)
	{
		return verse::Persona::ToJson(__0);
	}

	UFUNCTION(Verse = (verse_callable, read_only, decides, name = "ToJson"))
	static TOptional<verse::string> ToJsonFromArray(TArray<verse::type> const& __0)
	{
		return verse::Persona::ToJson(__0);
	}

	UFUNCTION(Verse = (verse_callable, read_only, decides))
	static TOptional<FVerseValue> FromJson(verse::string const& __0, verse::type t)
	{
		return verse::Persona::FromJson(__0, t);
	}

	UFUNCTION(Verse = (verse_callable, read_only, decides, name = "FromJson(:[]char,:[]subtype(t) where t)"))
	static TOptional<TArray<TOptional<FVerseValue>>> FromJsonFromArray(verse::string const& __0, TArray<verse::type> const& __1)
	{
		return verse::Persona::FromJson(__0, __1);
	}

	UFUNCTION(Verse = (verse_callable, read_only, decides))
	static TOptional<FVerseValue> Cast(FVerseValue const& __0, verse::type t)
	{
		return verse::Persona::Cast(__0, t);
	}
};
} // namespace verse
