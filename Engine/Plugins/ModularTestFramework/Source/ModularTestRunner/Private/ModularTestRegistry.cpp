// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "ModularTestRegistry.h"

#if WITH_MODULAR_TEST_RUNNER

#include "ModularTest.h"
#include "ModularTestLog.h"

FModularTestRegistry& FModularTestRegistry::Get()
{
	static FModularTestRegistry Instance;
	return Instance;
}

const TMap<FString, FModularTestRegistration>& FModularTestRegistry::GetAllRegistrations() const
{
	return Registrations;
}

void FModularTestRegistry::AddDiscoveredTest(const FString& PluginName, const FString& TestCompanion, TSubclassOf<UModularTest> TestClass)
{
	if (!TestClass)
	{
		return;
	}

	if (TestCompanion.IsEmpty())
	{
		UE_LOGF(LogModularTest, Error, "[ModularTestRegistry] AddDiscoveredTest called with empty TestCompanion for parent '%ls'; ignoring.", *PluginName);
		return;
	}

	if (DiscoveryErrors.Contains(TestCompanion))
	{
		return;
	}

	FModularTestRegistration& Registration = Registrations.FindOrAdd(PluginName);
	Registration.PluginName = PluginName;

	UClass* RawClass = TestClass.Get();
	for (const FRegisteredTestClass& Existing : Registration.TestClasses)
	{
		if (Existing.TestClass.Get() == RawClass && Existing.TestCompanion == TestCompanion)
		{
			return;
		}
	}

	FRegisteredTestClass NewEntry;
	NewEntry.TestCompanion = TestCompanion;
	NewEntry.TestClass = TStrongObjectPtr<UClass>(RawClass);
	Registration.TestClasses.Add(MoveTemp(NewEntry));
}

void FModularTestRegistry::AddDiscoveredNativeTest(const FString& PluginName, const FString& TestCompanion, FAutomationTestBase& Test, FName OwningModule)
{
	if (TestCompanion.IsEmpty() || DiscoveryErrors.Contains(TestCompanion))
	{
		return;
	}

	FModularTestRegistration& Registration = Registrations.FindOrAdd(PluginName);
	Registration.PluginName = PluginName;

	const bool bAlreadyRegistered = Registration.NativeTests.ContainsByPredicate([&Test, &TestCompanion](const FRegisteredNativeTest& Existing)
	{
		return Existing.Test == &Test && Existing.TestCompanion == TestCompanion;
	});

	if (bAlreadyRegistered)
	{
		return;
	}

	Registration.NativeTests.Add({ TestCompanion, &Test, OwningModule });
}

void FModularTestRegistry::RemoveNativeTest(const FAutomationTestBase& Test)
{
	for (TMap<FString, FModularTestRegistration>::TIterator ParentIt(Registrations); ParentIt; ++ParentIt)
	{
		FModularTestRegistration& Registration = ParentIt.Value();
		Registration.NativeTests.RemoveAll([&Test](const FRegisteredNativeTest& Entry)
		{
			return Entry.Test == &Test;
		});

		if (Registration.TestClasses.IsEmpty() && Registration.NativeTests.IsEmpty())
		{
			ParentIt.RemoveCurrent();
		}
	}
}

const FModularTestRegistration* FModularTestRegistry::FindRegistration(const FString& PluginName) const
{
	return Registrations.Find(PluginName);
}

void FModularTestRegistry::Clear()
{
	Registrations.Empty();
	PluginDependencies.Empty();
	CompanionDependencies.Empty();
	DiscoveryErrors.Empty();
}

void FModularTestRegistry::RecordDiscoveryError(const FString& TestCompanionName, const FString& Source, const FString& Message)
{
	DiscoveryErrors.FindOrAdd(TestCompanionName).Add(Source, Message);
	RemoveCompanionRegistrations(TestCompanionName);
}

const TMap<FString, TMap<FString, FString>>& FModularTestRegistry::GetDiscoveryErrors() const
{
	return DiscoveryErrors;
}

void FModularTestRegistry::RemoveCompanionRegistrations(const FString& TestCompanionName)
{
	for (TMap<FString, FModularTestRegistration>::TIterator ParentIt(Registrations); ParentIt; ++ParentIt)
	{
		FModularTestRegistration& Registration = ParentIt.Value();
		Registration.TestClasses.RemoveAll([&TestCompanionName](const FRegisteredTestClass& Entry)
		{
			return Entry.TestCompanion == TestCompanionName;
		});

		Registration.NativeTests.RemoveAll([&TestCompanionName](const FRegisteredNativeTest& Entry)
		{
			return Entry.TestCompanion == TestCompanionName;
		});

		// An empty registration would still be walked when buckets are built, so drop the parent too.
		if (Registration.TestClasses.IsEmpty() && Registration.NativeTests.IsEmpty())
		{
			ParentIt.RemoveCurrent();
		}
	}
}

void FModularTestRegistry::RemoveCompanion(const FString& TestCompanionName)
{
	check(IsInGameThread());

	RemoveCompanionRegistrations(TestCompanionName);

	CompanionDependencies.Remove(TestCompanionName);

	for (TMap<FString, TSet<FString>>::TIterator DependencyIt(CompanionDependencies); DependencyIt; ++DependencyIt)
	{
		TSet<FString>& Prerequisites = DependencyIt.Value();
		Prerequisites.Remove(TestCompanionName);

		if (Prerequisites.IsEmpty())
		{
			DependencyIt.RemoveCurrent();
		}
	}
}

bool FModularTestRegistry::HasPythonFileChanged(const FString& PyFile, const FPythonFileFingerprint& Current) const
{
	const FPythonFileFingerprint* Prior = PythonFileFingerprints.Find(PyFile);
	if (!Prior)
	{
		return true;
	}

	return *Prior != Current;
}

void FModularTestRegistry::RecordPythonFile(const FString& PyFile, const FPythonFileFingerprint& Current)
{
	PythonFileFingerprints.Add(PyFile, Current);
}

void FModularTestRegistry::ForgetPythonFile(const FString& PyFile)
{
	PythonFileFingerprints.Remove(PyFile);
}

void FModularTestRegistry::GetTrackedPythonFiles(TArray<FString>& OutFiles) const
{
	PythonFileFingerprints.GetKeys(OutFiles);
}

#endif // WITH_MODULAR_TEST_RUNNER
