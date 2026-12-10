// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "uLang/Common/Text/Symbol.h"

namespace uLang
{

/**
 * Common parent class for objects with a name.
 * Used for identifying, sorting, etc.
 **/
class CNamed
{
public:

    // Common Methods

    explicit CNamed(const CSymbol& Name) : _Name(Name)   {}
    CNamed(const CNamed& Source) : _Name(Source._Name)   {}
    CNamed & operator=(const CNamed & Source)            { _Name = Source._Name; return *this; }

    // Converter Methods

    operator const CSymbol& () const                     { return _Name; }

    // Comparison Methods - used for sorting etc.

    bool operator==(const CSymbol& Name) const           { return _Name == Name; }
    bool operator!=(const CSymbol& Name) const           { return _Name != Name; }

    // Accessor Methods

    const CSymbol& GetName() const                       { return _Name; }

    CUTF8StringView AsNameStringView() const             { return _Name.AsStringView(); }
    const char*     AsNameCString() const                { return _Name.AsCString(); }

protected:

    // Data Members

    CSymbol _Name;

};  // CNamed

}