// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#if WITH_TESTS

#include "CoreMinimal.h"
#include "Tests/TestHarnessAdapter.h"
#include "PluginManager.h"

namespace UE::Projects::Private::PluginDependencyResolutionTests
{
	constexpr const TCHAR* TestPlatform = TEXT("TestPlatform");
	constexpr const TCHAR* TargetPluginName = TEXT("Target");

	FPluginReferenceDescriptor MakeReference(const TCHAR* Name, bool bEnabled = true, bool bOptional = false)
	{
		FPluginReferenceDescriptor Reference(Name, bEnabled);
		Reference.bOptional = bOptional;
		return Reference;
	}

	FPluginDescriptor MakeDescriptor(TArray<FPluginReferenceDescriptor> References = {})
	{
		FPluginDescriptor Descriptor;
		Descriptor.Plugins = MoveTemp(References);
		return Descriptor;
	}

	/** Runs a single resolution pass from Root, the way the plugin manager does for each top-level plugin reference */
	TSet<FString> ResolveFromRoot(const TMap<FString, FPluginDescriptor>& Descriptors, const TSet<FString>& AllowedOptionalDependencies = TSet<FString>())
	{
		TSet<FString> EnabledPluginNames;
		const bool bSuccess = FPluginManager::ConfigureEnabledPluginForTargetForTest(FPluginReferenceDescriptor(TEXT("Root"), true), Descriptors,
			TestPlatform, EBuildConfiguration::Development, EBuildTargetType::Game, AllowedOptionalDependencies, EnabledPluginNames);
		CHECK(bSuccess);
		return EnabledPluginNames;
	}

	/**
	 * Root depends on First then Second, and both depend on Target. The resolution is breadth-first, so First's reference
	 * to Target is the first one seen.
	 */
	TMap<FString, FPluginDescriptor> MakeDiamond(const FPluginReferenceDescriptor& FirstToTarget, const FPluginReferenceDescriptor& SecondToTarget)
	{
		TMap<FString, FPluginDescriptor> Descriptors;
		Descriptors.Add(TEXT("Root"), MakeDescriptor({ MakeReference(TEXT("First")), MakeReference(TEXT("Second")) }));
		Descriptors.Add(TEXT("First"), MakeDescriptor({ FirstToTarget }));
		Descriptors.Add(TEXT("Second"), MakeDescriptor({ SecondToTarget }));
		Descriptors.Add(TargetPluginName, MakeDescriptor());
		return Descriptors;
	}
}

// Staged plugin manifests drop "Optional" from disabled references, so IKRig's optional reference to UAFAnimNode becomes a
// plain disabled reference. When it was the first reference seen, it hid the enabled references from other plugins (FORT-1165477).
TEST_CASE_NAMED(FProjectsPluginDependencyDisabledReferenceSeenFirst, "System::Engine::Projects::PluginManager::DependencyResolution::DisabledReferenceSeenFirst", "[ApplicationContextMask][SmokeFilter]")
{
	using namespace UE::Projects::Private::PluginDependencyResolutionTests;

	const TSet<FString> Enabled = ResolveFromRoot(MakeDiamond(MakeReference(TargetPluginName, /*bEnabled=*/ false), MakeReference(TargetPluginName)));

	CHECK(Enabled.Contains(TEXT("First")));
	CHECK(Enabled.Contains(TEXT("Second")));
	CHECK_MESSAGE(TEXT("An enabled reference must enable the plugin even when a disabled reference to it was seen first"), Enabled.Contains(TargetPluginName));
}

TEST_CASE_NAMED(FProjectsPluginDependencyPlatformFilteredReferenceSeenFirst, "System::Engine::Projects::PluginManager::DependencyResolution::PlatformFilteredReferenceSeenFirst", "[ApplicationContextMask][SmokeFilter]")
{
	using namespace UE::Projects::Private::PluginDependencyResolutionTests;

	FPluginReferenceDescriptor OtherPlatformReference = MakeReference(TargetPluginName);
	OtherPlatformReference.SetPlatformAllowList({ TEXT("OtherPlatform") });

	const TSet<FString> Enabled = ResolveFromRoot(MakeDiamond(OtherPlatformReference, MakeReference(TargetPluginName)));

	CHECK_MESSAGE(TEXT("An enabled reference must enable the plugin even when a reference filtered out by platform was seen first"), Enabled.Contains(TargetPluginName));
}

TEST_CASE_NAMED(FProjectsPluginDependencyFilteredReferenceThenOptional, "System::Engine::Projects::PluginManager::DependencyResolution::FilteredReferenceThenOptional", "[ApplicationContextMask][SmokeFilter]")
{
	using namespace UE::Projects::Private::PluginDependencyResolutionTests;

	// A filtered-out reference must not count as a non-optional requirement either, or the later allowed optional reference is not queued
	const TSet<FString> Enabled = ResolveFromRoot(
		MakeDiamond(MakeReference(TargetPluginName, /*bEnabled=*/ false), MakeReference(TargetPluginName, /*bEnabled=*/ true, /*bOptional=*/ true)),
		{ TEXT("Root"), TEXT("First"), TEXT("Second"), TargetPluginName });

	CHECK_MESSAGE(TEXT("An allowed optional reference must enable the plugin even when a disabled reference to it was seen first"), Enabled.Contains(TargetPluginName));
}

TEST_CASE_NAMED(FProjectsPluginDependencyEnabledReferenceSeenFirst, "System::Engine::Projects::PluginManager::DependencyResolution::EnabledReferenceSeenFirst", "[ApplicationContextMask][SmokeFilter]")
{
	using namespace UE::Projects::Private::PluginDependencyResolutionTests;

	const TSet<FString> Enabled = ResolveFromRoot(MakeDiamond(MakeReference(TargetPluginName), MakeReference(TargetPluginName, /*bEnabled=*/ false)));

	CHECK(Enabled.Contains(TargetPluginName));
}

TEST_CASE_NAMED(FProjectsPluginDependencyDisabledReferenceOnly, "System::Engine::Projects::PluginManager::DependencyResolution::DisabledReferenceOnly", "[ApplicationContextMask][SmokeFilter]")
{
	using namespace UE::Projects::Private::PluginDependencyResolutionTests;

	const TSet<FString> Enabled = ResolveFromRoot(MakeDiamond(MakeReference(TargetPluginName, /*bEnabled=*/ false), MakeReference(TargetPluginName, /*bEnabled=*/ false)));

	CHECK(Enabled.Contains(TEXT("First")));
	CHECK(Enabled.Contains(TEXT("Second")));
	CHECK_MESSAGE(TEXT("Disabled references alone must not enable the plugin"), !Enabled.Contains(TargetPluginName));
}

#endif // WITH_TESTS
