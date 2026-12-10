// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.
#pragma once

#if WITH_VERSE_BPVM
#include "VerseString.h"
#include "IVersePrintModule.h"
#include "Localization/VerseMessage.h"
#include "Modules/ModuleManager.h"

namespace CmdRunner
{

class VersePrintHandler : public IVersePrintHandler
{
public:
    using CPrintFunction = void (*)(verse::string const&);
    using CPrintMessageFunction = void (*)(TNonNullPtr<verse::message>, const UObject* WorldContext);

    VersePrintHandler(CPrintFunction Print, CPrintMessageFunction PrintMessage)
        : PrintImplementation(Print), PrintMessageImplementation(PrintMessage)
    {
        if (VerseModule)
        {
            VerseModule->RegisterPrintHandler(this);
        }
    }

    virtual ~VersePrintHandler()
    {
        if (VerseModule)
        {
            VerseModule->UnregisterPrintHandler(this);
        }
    }

    void Print(verse::string const& Message,
               TOptional<double> const& Duration,
               TOptional<verse::color> const& Color) override
    {
        PrintImplementation(Message);
    }

    void Print(TNonNullPtr<verse::message> Message,
               TOptional<double> const& Duration,
               TOptional<verse::color> const& Color, const UObject* WorldContext) override
    {
        PrintMessageImplementation(Message, WorldContext);
    }


private:
    IVersePrintModule* VerseModule = &FModuleManager::LoadModuleChecked<IVersePrintModule>(FName(TEXT("VersePrint")));
    CPrintFunction PrintImplementation;
    CPrintMessageFunction PrintMessageImplementation;
};

}
#endif