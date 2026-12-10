// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "VersePersona.h"
#include "VerseTestScriptCore.gen.h"

TOptional<FVerseValue> verse::VerseTestScriptCmd::PersonaFromJsonWithFieldFallback(verse::string const& Arg, verse::type Type)
{
    TOptional<TArray<TOptional<FVerseValue>>> Values = verse::Persona::FromJson([](const FJsonValue&, const UClass&) -> UObject* { return nullptr; }, Arg, TArray<verse::type>{Type}, verse::Persona::EFieldFallback::DefaultValue);
    return Values ? (*Values)[0] : TOptional<FVerseValue>{};
}
