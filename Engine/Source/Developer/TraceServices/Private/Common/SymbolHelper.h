// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Internationalization/Text.h"
#include "Misc/ConfigContext.h"

#define LOCTEXT_NAMESPACE "UE::Insights::FSymbolHelper"

namespace TraceServices
{
	class FSymbolHelper
	{
	public:
	
	#if NO_LOGGING
    	typedef FNoLoggingCategory FLogCategoryAlias;
    #else
    	typedef FLogCategoryBase FLogCategoryAlias;
    #endif

		/**
		 * Get the list of symbol search paths declared in the UnrealInsightsSettings.ini configuration file.
		 * @param LogCategory The category the messages should be emitted to.
		 * @param OutSearchPaths An array that will hold any found paths.
		 * @return Array of found search paths.
		 */
		static void GetPathsFromConfiguration(const FLogCategoryAlias& LogCategory, TArray<FString>& OutSearchPaths)
		{
			FString SettingsIni;
			TArray<FString> SymbolSearchPaths;

			if (FConfigContext::ReadIntoGConfig().Load(TEXT("UnrealInsightsSettings"), SettingsIni))
			{
				GConfig->GetArray(TEXT("Insights.Symbols"), TEXT("SymbolSearchPaths"), SymbolSearchPaths, SettingsIni);
			}

#if !NO_LOGGING
			if (SymbolSearchPaths.IsEmpty())
			{
				UE_LOG_REF(LogCategory, Log, TEXT("[Insights.Symbols] SymbolSearchPaths not set"));
			}
			else
			{
				for (const FString& Path : SymbolSearchPaths)
				{
					UE_LOG_REF(LogCategory, Log, TEXT("[Insights.Symbols] +SymbolSearchPaths=%s"), *Path);
				}
			}
#endif

			OutSearchPaths += SymbolSearchPaths;
		}
	};

} // namespace TraceServices

#undef LOCTEXT_NAMESPACE
