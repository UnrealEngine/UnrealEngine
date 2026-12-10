// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Misc/Optional.h"
#include "Temporary.Diagnostics.cvar_float.gen.h"
#include "Temporary.Diagnostics.cvar_int.gen.h"
#include "Temporary.Diagnostics.cvar_logic.gen.h"
#include "Temporary.Diagnostics.cvar_string.gen.h"
#include "UnrealEngineExperimental.Diagnostics.ConsoleVariables.gen.h"
#include "VerseString.h"

enum class EVerseTrue : uint8;

namespace verse::ConsoleVariables
{
	/** Verse API */
	TOptional<EVerseTrue> IsCVarEnabled(verse::string const& Name);
	TOptional<bool> GetCVarAsLogic(verse::string const& Name);
	TOptional<int64> GetCVarAsInt(verse::string const& Name);
	TOptional<double> GetCVarAsFloat(verse::string const& Name);
	TOptional<verse::string> GetCVarAsString(verse::string const& Name);
}

namespace verse
{
	class cvar_logic : public UObject
	{
		CVAR_LOGIC_BODY()
	public:
		/** Verse API */
		TOptional<EVerseTrue> Register(bool bDefaultValue, verse::string const& Help);
		TOptional<bool> Get();
		TVal<verse::string> Name;
	};

	class cvar_int : public UObject
	{
		CVAR_INT_BODY()
	public:
		/** Verse API */
		TOptional<EVerseTrue> Register(int64 DefaultValue, verse::string const& Help);
		TOptional<int64> Get();
		TVal<verse::string> Name;
	};

	class cvar_float : public UObject
	{
		CVAR_FLOAT_BODY()
	public:
		/** Verse API */
		TOptional<EVerseTrue> Register(double DefaultValue, verse::string const& Help);
		TOptional<double> Get();
		TVal<verse::string> Name;
	};

	class cvar_string : public UObject
	{
		CVAR_STRING_BODY()
	public:
		/** Verse API */
		TOptional<EVerseTrue> Register(verse::string const& DefaultValue, verse::string const& Help);
		TOptional<verse::string> Get();
		TVal<verse::string> Name;
	};
}
