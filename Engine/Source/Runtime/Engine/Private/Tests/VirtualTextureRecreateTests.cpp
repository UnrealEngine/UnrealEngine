// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "HAL/IConsoleManager.h"
#include "Logging/LogScopedVerbosityOverride.h"
#include "Misc/AutomationTest.h"
#include "Misc/OutputDevice.h"
#include "Misc/OutputDeviceRedirector.h"
#include "VirtualTexturing.h"

#include <atomic>

#if WITH_DEV_AUTOMATION_TESTS

namespace UE::VirtualTextureRecreateTests
{
	/** Counts how often all virtual textures are recreated, from construction to destruction. */
	class FRecreateCounter : public FOutputDevice
	{
	public:
		FRecreateCounter()
		{
			// Lines logged before now don't count.
			GLog->Flush();
			GLog->AddOutputDevice(this);
		}

		virtual ~FRecreateCounter() override
		{
			GLog->RemoveOutputDevice(this);
		}

		virtual void Serialize(const TCHAR* Text, ELogVerbosity::Type Verbosity, const FName& Category) override
		{
			Count += FCString::Strstr(Text, TEXT("Recreating virtual texture pools.")) ? 1 : 0;
		}

		int32 Take()
		{
			GLog->Flush();
			return Count.exchange(0);
		}

	private:
		// The log can write from another thread.
		std::atomic<int32> Count = 0;
	};
}

// Catches a setting that the recreation doesn't watch, so virtual textures keep their old size or anisotropy after a change.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FVirtualTextureRecreateOnScalabilityChangeTest, "System.Engine.VirtualTexture.RecreateOnScalabilityChange",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::ClientContext | EAutomationTestFlags::EngineFilter)

bool FVirtualTextureRecreateOnScalabilityChangeTest::RunTest(const FString& Parameters)
{
	const FName Tag(TEXT("VirtualTextureRecreateTest"));
	IConsoleManager& ConsoleManager = IConsoleManager::Get();
	LOG_SCOPE_VERBOSITY_OVERRIDE(LogVirtualTexturing, ELogVerbosity::Display);
	ConsoleManager.CallAllConsoleVariableSinks();
	UE::VirtualTextureRecreateTests::FRecreateCounter Recreated;
	int32 NumTested = 0;

	// r.VT.RVT.TileCountBias sets the same value as the variable of group 0, so either of the two can hold what was set before.
	IConsoleVariable* GroupZeroAlias = ConsoleManager.FindConsoleVariable(TEXT("r.VT.RVT.TileCountBias"));
	if (!GroupZeroAlias)
	{
		AddError(TEXT("r.VT.RVT.TileCountBias doesn't exist"));
		return false;
	}

	for (const TCHAR* Name : { TEXT("r.VT.MaxAnisotropy"), TEXT("r.VT.RVT.TileCountBias.Group0"), TEXT("r.VT.RVT.TileCountBias.Group1"), TEXT("r.VT.RVT.TileCountBias.Group2") })
	{
		IConsoleVariable* Variable = ConsoleManager.FindConsoleVariable(Name);
		if (!Variable)
		{
			AddError(FString::Printf(TEXT("%s doesn't exist"), Name));
			return false;
		}
		const bool bGroupZero = FCString::Strcmp(Name, TEXT("r.VT.RVT.TileCountBias.Group0")) == 0;
		if ((Variable->GetFlags() & ECVF_SetByMask) >= ECVF_SetByCode || (bGroupZero && (GroupZeroAlias->GetFlags() & ECVF_SetByMask) >= ECVF_SetByCode))
		{
			AddInfo(FString::Printf(TEXT("Skipped %s: code or something with a higher priority has set it"), Name));
			continue;
		}
		++NumTested;

		const float Original = Variable->GetFloat();
		const FString Changed = FString::FromInt(Variable->GetInt() + 1);
		Variable->Set(*Changed, ECVF_SetByCode, Tag);
		ConsoleManager.CallAllConsoleVariableSinks();
		TestEqual(FString::Printf(TEXT("A new value of %s recreates the virtual textures once"), Name), Recreated.Take(), 1);

		Variable->Set(*Changed, ECVF_SetByCode, Tag);
		ConsoleManager.CallAllConsoleVariableSinks();
		TestEqual(FString::Printf(TEXT("The same value of %s recreates nothing"), Name), Recreated.Take(), 0);

		if (Variable->IsVariableFloat())
		{
			// The size bias is a whole number, so a new fraction changes no texture.
			for (const TCHAR* Fraction : { TEXT(".2"), TEXT(".4") })
			{
				Variable->Set(*(Changed + Fraction), ECVF_SetByCode, Tag);
				ConsoleManager.CallAllConsoleVariableSinks();
				TestEqual(FString::Printf(TEXT("Adding the fraction %s to %s recreates nothing"), Fraction, Name), Recreated.Take(), 0);
			}
		}

		Variable->Unset(ECVF_SetByCode, Tag);
		// If the value was set through the other name, setting and unsetting that one brings it back. Both happen before the
		// sinks run, so they see one change.
		if (bGroupZero && Variable->GetFloat() != Original)
		{
			GroupZeroAlias->Set(*Changed, ECVF_SetByCode, Tag);
			GroupZeroAlias->Unset(ECVF_SetByCode, Tag);
		}
		ConsoleManager.CallAllConsoleVariableSinks();
		TestEqual(FString::Printf(TEXT("The old value of %s recreates them again"), Name), Recreated.Take(), 1);
	}
	TestTrue(TEXT("At least one variable could be tested"), NumTested > 0);
	return true;
}

#endif // WITH_DEV_AUTOMATION_TESTS
