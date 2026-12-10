// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Diagnostics/VerseConsoleVariables.h"
#include "AutoRTFM.h"
#include "HAL/IConsoleManager.h"
#include "Math/NumericLimits.h"
#include "Math/UnrealMathUtility.h"
#include "Misc/CString.h"
#include "Templates/Function.h"
#include "VerseLogging.h"

#include "Verse.h"
#include "Temporary.Diagnostics.cvar_float.gen.ipp"
#include "Temporary.Diagnostics.cvar_int.gen.ipp"
#include "Temporary.Diagnostics.cvar_logic.gen.ipp"
#include "Temporary.Diagnostics.cvar_string.gen.ipp"
#include "UnrealEngineExperimental.Diagnostics.ConsoleVariables.gen.ipp"

namespace verse
{
	namespace ConsoleVariables::Utils
	{
		// Native-only, private utility methods.
		namespace
		{
			/** Verse may only register <Owner>.Verse.<Name>. No native cvar has Verse as its second segment, so Verse can't take
			  * the name of a cvar a module registers later, which would leave that module's cvar unregistered.
			  * -dpcvars splits on ',' and '=', and the console splits on whitespace and reads '@' as <cvar>@<platform>, so a name holding them could not be set.
			  */
			bool IsValidRegisterName(const FString& CVarName)
			{
				for (const TCHAR Character : CVarName)
				{
					if (FChar::IsWhitespace(Character) || Character == TEXT('=') || Character == TEXT(',') || Character == TEXT('@'))
					{
						UE_LOGF(LogVerseFramework, Error, "Can't register cvar '%ls': the name contains whitespace, '=', ',' or '@'.", *CVarName);
						return false;
					}
				}

				TArray<FString> Segments;
				CVarName.ParseIntoArray(Segments, TEXT("."), /*InCullEmpty=*/ false);
				const bool bHasEmptySegment = Segments.ContainsByPredicate([](const FString& Segment) { return Segment.IsEmpty(); });
				if (Segments.Num() < 3 || bHasEmptySegment || !Segments[1].Equals(TEXT("Verse"), ESearchCase::IgnoreCase))
				{
					UE_LOGF(LogVerseFramework, Error, "Can't register cvar '%ls': Verse can only register names of the form <Owner>.Verse.<Name>, such as MyGame.Verse.BoostScale.", *CVarName);
					return false;
				}

				return true;
			}

			/** Keeps an existing cvar of the expected type, and its value, or registers a new one.
			  * Runs outside the Verse transaction and is not undone on abort: registering again is harmless.
			  * Never ECVF_Cheat: a cheat cvar registered this late drops values set earlier from ini, -dpcvars or hotfixes.
			  */
			TOptional<EVerseTrue> FindOrRegister(const FString& CVarName, TFunctionRef<bool(const IConsoleVariable&)> IsExpectedType, TFunctionRef<IConsoleVariable*(IConsoleManager&)> Register)
			{
				bool bExists = false;
				bool bIsExpectedType = false;
				bool bRegistered = false;
				AutoRTFM::Open([&CVarName, &IsExpectedType, &Register, &bExists, &bIsExpectedType, &bRegistered]
				{
					IConsoleManager& ConsoleManager = IConsoleManager::Get();

					// FindConsoleObject skips the placeholder an earlier ini, -dpcvars or hotfix value creates, so Register copies that value in.
					IConsoleObject* Existing = ConsoleManager.FindConsoleObject(*CVarName);
					if (Existing != nullptr)
					{
						IConsoleVariable* ExistingVariable = Existing->AsVariable();
						bIsExpectedType = ExistingVariable != nullptr && IsExpectedType(*ExistingVariable);

						// Registering over an unregistered cvar reactivates it with its old type, so only an expected-type one may go on.
						if (!bIsExpectedType || !Existing->TestFlags(ECVF_Unregistered))
						{
							bExists = true;
							return;
						}
					}

					// Check what came back too: a cvar another caller registered first under this name would keep its own type.
					IConsoleVariable* Registered = Register(ConsoleManager);
					bRegistered = Registered != nullptr && IsExpectedType(*Registered);
				});

				if (bExists)
				{
					if (!bIsExpectedType)
					{
						UE_LOGF(LogVerseFramework, Error, "Can't register cvar '%ls': it already exists with a different type.", *CVarName);
						return {};
					}

					UE_LOGF(LogVerseFramework, Verbose, "Cvar '%ls' already exists, keeping it and its value.", *CVarName);
					return EVerseTrue::Value;
				}

				if (!bRegistered)
				{
					UE_LOGF(LogVerseFramework, Error, "Failed to register cvar '%ls'.", *CVarName);
					return {};
				}

				UE_LOGF(LogVerseFramework, Log, "Registered cvar '%ls'.", *CVarName);
				return EVerseTrue::Value;
			}

			TOptional<EVerseTrue> RegisterBool(const FString& CVarName, bool bDefaultValue, const FString& Help)
			{
				if (!IsValidRegisterName(CVarName))
				{
					return {};
				}

				return FindOrRegister(CVarName,
					[](const IConsoleVariable& CVar) { return CVar.IsVariableBool(); },
					[&CVarName, bDefaultValue, &Help](IConsoleManager& ConsoleManager) { return ConsoleManager.RegisterConsoleVariable(*CVarName, bDefaultValue, *Help, ECVF_Default); });
			}

			TOptional<EVerseTrue> RegisterInt(const FString& CVarName, int64 DefaultValue, const FString& Help)
			{
				if (!IsValidRegisterName(CVarName))
				{
					return {};
				}

				// Int cvars are 32-bit.
				if (DefaultValue < MIN_int32 || DefaultValue > MAX_int32)
				{
					UE_LOGF(LogVerseFramework, Error, "Can't register cvar '%ls': the default value %lld does not fit in 32 bits.", *CVarName, DefaultValue);
					return {};
				}

				const int32 DefaultValue32 = static_cast<int32>(DefaultValue);
				return FindOrRegister(CVarName,
					[](const IConsoleVariable& CVar) { return CVar.IsVariableInt(); },
					[&CVarName, DefaultValue32, &Help](IConsoleManager& ConsoleManager) { return ConsoleManager.RegisterConsoleVariable(*CVarName, DefaultValue32, *Help, ECVF_Default); });
			}

			TOptional<EVerseTrue> RegisterFloat(const FString& CVarName, double DefaultValue, const FString& Help)
			{
				if (!IsValidRegisterName(CVarName))
				{
					return {};
				}

				// Float cvars are 32-bit.
				if (!FMath::IsFinite(DefaultValue) || FMath::Abs(DefaultValue) > TNumericLimits<float>::Max())
				{
					UE_LOGF(LogVerseFramework, Error, "Can't register cvar '%ls': the default value %f is not a finite 32-bit float.", *CVarName, DefaultValue);
					return {};
				}

				const float DefaultValueFloat = static_cast<float>(DefaultValue);
				return FindOrRegister(CVarName,
					[](const IConsoleVariable& CVar) { return CVar.IsVariableFloat(); },
					[&CVarName, DefaultValueFloat, &Help](IConsoleManager& ConsoleManager) { return ConsoleManager.RegisterConsoleVariable(*CVarName, DefaultValueFloat, *Help, ECVF_Default); });
			}

			TOptional<EVerseTrue> RegisterString(const FString& CVarName, const FString& DefaultValue, const FString& Help)
			{
				if (!IsValidRegisterName(CVarName))
				{
					return {};
				}

				return FindOrRegister(CVarName,
					[](const IConsoleVariable& CVar) { return CVar.IsVariableString(); },
					[&CVarName, &DefaultValue, &Help](IConsoleManager& ConsoleManager) { return ConsoleManager.RegisterConsoleVariable(*CVarName, DefaultValue, *Help, ECVF_Default); });
			}

			TOptional<bool> GetBool(const FString& CVarName)
			{
				if (const IConsoleVariable* CVar = IConsoleManager::Get().FindConsoleVariable(*CVarName))
				{
					if (CVar->IsVariableBool())
					{
						return CVar->GetBool();
					}

					UE_LOGF(LogVerseFramework, Error, "Cvar '%ls' is not a bool.", *CVarName);
				}
				return {};
			}

			TOptional<int64> GetInt(const FString& CVarName)
			{
				if (const IConsoleVariable* CVar = IConsoleManager::Get().FindConsoleVariable(*CVarName))
				{
					if (CVar->IsVariableInt())
					{
						return static_cast<int64>(CVar->GetInt());
					}

					UE_LOGF(LogVerseFramework, Error, "Cvar '%ls' is not an int.", *CVarName);
				}
				return {};
			}

			TOptional<double> GetFloat(const FString& CVarName)
			{
				if (const IConsoleVariable* CVar = IConsoleManager::Get().FindConsoleVariable(*CVarName))
				{
					if (CVar->IsVariableFloat())
					{
						return static_cast<double>(CVar->GetFloat());
					}

					UE_LOGF(LogVerseFramework, Error, "Cvar '%ls' is not a float.", *CVarName);
				}
				return {};
			}

			TOptional<verse::string> GetString(const FString& CVarName)
			{
				if (const IConsoleVariable* CVar = IConsoleManager::Get().FindConsoleVariable(*CVarName))
				{
					if (CVar->IsVariableString())
					{
						return FStringToVerseString(CVar->GetString());
					}

					UE_LOGF(LogVerseFramework, Error, "Cvar '%ls' is not a string.", *CVarName);
				}
				return {};
			}
		} // namespace
	} // namespace ConsoleVariables::Utils

	namespace ConsoleVariables
	{
		/** Reads the cvar by its type: GetBool is unimplemented() on a ranged cvar and ensures on an FName one, so it can't be called on any cvar.
		  * A true bool, a non-zero int or float, or a string such as "true" or "1" is enabled.
		  */
		TOptional<EVerseTrue> IsCVarEnabled(verse::string const& Name)
		{
			const IConsoleVariable* CVar = IConsoleManager::Get().FindConsoleVariable(*VerseStringToFString(Name));
			if (CVar == nullptr)
			{
				return {};
			}

			bool bEnabled = false;
			if (CVar->IsVariableBool())
			{
				bEnabled = CVar->GetBool();
			}
			else if (CVar->IsVariableInt())
			{
				bEnabled = CVar->GetInt() != 0;
			}
			else if (CVar->IsVariableFloat())
			{
				bEnabled = CVar->GetFloat() != 0.0f;
			}
			else if (CVar->IsVariableString())
			{
				bEnabled = FCString::ToBool(*CVar->GetString());
			}

			if (!bEnabled)
			{
				return {};
			}
			return EVerseTrue::Value;
		}

		TOptional<bool> GetCVarAsLogic(verse::string const& Name)
		{
			return Utils::GetBool(VerseStringToFString(Name));
		}

		TOptional<int64> GetCVarAsInt(verse::string const& Name)
		{
			return Utils::GetInt(VerseStringToFString(Name));
		}

		TOptional<double> GetCVarAsFloat(verse::string const& Name)
		{
			return Utils::GetFloat(VerseStringToFString(Name));
		}

		TOptional<verse::string> GetCVarAsString(verse::string const& Name)
		{
			return Utils::GetString(VerseStringToFString(Name));
		}
	} // namespace ConsoleVariables

	TOptional<EVerseTrue> cvar_logic::Register(bool bDefaultValue, verse::string const& Help)
	{
		return ConsoleVariables::Utils::RegisterBool(VerseStringToFString(Name), bDefaultValue, VerseStringToFString(Help));
	}

	TOptional<bool> cvar_logic::Get()
	{
		return ConsoleVariables::Utils::GetBool(VerseStringToFString(Name));
	}

	TOptional<EVerseTrue> cvar_int::Register(int64 DefaultValue, verse::string const& Help)
	{
		return ConsoleVariables::Utils::RegisterInt(VerseStringToFString(Name), DefaultValue, VerseStringToFString(Help));
	}

	TOptional<int64> cvar_int::Get()
	{
		return ConsoleVariables::Utils::GetInt(VerseStringToFString(Name));
	}

	TOptional<EVerseTrue> cvar_float::Register(double DefaultValue, verse::string const& Help)
	{
		return ConsoleVariables::Utils::RegisterFloat(VerseStringToFString(Name), DefaultValue, VerseStringToFString(Help));
	}

	TOptional<double> cvar_float::Get()
	{
		return ConsoleVariables::Utils::GetFloat(VerseStringToFString(Name));
	}

	TOptional<EVerseTrue> cvar_string::Register(verse::string const& DefaultValue, verse::string const& Help)
	{
		return ConsoleVariables::Utils::RegisterString(VerseStringToFString(Name), VerseStringToFString(DefaultValue), VerseStringToFString(Help));
	}

	TOptional<verse::string> cvar_string::Get()
	{
		return ConsoleVariables::Utils::GetString(VerseStringToFString(Name));
	}
} // namespace verse
