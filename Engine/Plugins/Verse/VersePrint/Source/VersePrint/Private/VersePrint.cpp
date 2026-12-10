// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "VerseString.h"
#include "Colors/VerseColor.h"
#include "IVersePrintHandler.h"
#include "IVersePrintModule.h"
#include "Modules/ModuleManager.h"
#include "VerseContentScope.h"
#include "VersePredicts.h"

#include "VersePrint.gen.ipp"

namespace verse
{
	namespace Verse
	{
		void Print(verse::string const& Message, TOptional<double> const& Duration, TOptional<verse::color> const& Color)
		{
			if (VersePredicts().IsRunningInNonVkEditClientPredictsContext())
			{
				return;
			}

			// Delegate handling to any registered implementation
			if (IVersePrintModule* VerseModule = FModuleManager::GetModulePtr<IVersePrintModule>("VersePrint"))
			{
				VerseModule->Print(Message, Duration, Color);
			}
		}

		void Print(TNonNullPtr<verse::message> Message, TOptional<double> const& Duration, TOptional<verse::color> const& Color)
		{
			if (VersePredicts().IsRunningInNonVkEditClientPredictsContext())
			{
				return;
			}

			// Delegate handling to any registered implementation
			if (IVersePrintModule* VerseModule = FModuleManager::GetModulePtr<IVersePrintModule>("VersePrint"))
			{
				VerseModule->Print(Message, Duration, Color, verse::FContentScopeGuard::GetActiveScope()->GetWorldContext());
			}
		}
	}
}
