// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#if WITH_DEV_AUTOMATION_TESTS

#include "AnimBlueprintExtension.h"
#include "AnimBlueprintExtension_PropertyAccess.h"
#include "Animation/AnimBlueprint.h"
#include "Animation/AnimInstance.h"
#include "Containers/Array.h"
#include "CoreGlobals.h"
#include "Factories/AnimBlueprintFactory.h"
#include "Features/IModularFeature.h"
#include "Features/IModularFeatures.h"
#include "Kismet2/CompilerResultsLog.h"
#include "Kismet2/KismetEditorUtilities.h"
#include "Misc/AutomationTest.h"
#include "Misc/Guid.h"
#include "Misc/Paths.h"
#include "UObject/Package.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAnimBlueprintCompilesWithoutPropertyAccessEditorTest, "System.Engine.Animation.AnimBlueprint.CompilesWithoutPropertyAccessEditor", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

namespace UE::Private::AnimBlueprintPropertyAccessTest
{

static const FName PropertyAccessEditorFeatureName(TEXT("PropertyAccessEditor"));

/**
 * Unregisters every PropertyAccessEditor implementation for the lifetime of the scope, then
 * restores the exact set that was there before. This stands in for a project that turns engine
 * plugins off, or that runs against an install missing the PropertyAccessEditor plugin. The anim
 * blueprint compiler used to read address 0 in that state (UE-385596).
 */
class FScopedPropertyAccessEditorUnavailable
{
public:
	FScopedPropertyAccessEditorUnavailable()
	{
		IModularFeatures& ModularFeatures = IModularFeatures::Get();
		SavedImplementations = ModularFeatures.GetModularFeatureImplementations<IModularFeature>(PropertyAccessEditorFeatureName);
		for (IModularFeature* Implementation : SavedImplementations)
		{
			ModularFeatures.UnregisterModularFeature(PropertyAccessEditorFeatureName, Implementation);
		}
	}

	~FScopedPropertyAccessEditorUnavailable()
	{
		IModularFeatures& ModularFeatures = IModularFeatures::Get();
		for (IModularFeature* Implementation : SavedImplementations)
		{
			ModularFeatures.RegisterModularFeature(PropertyAccessEditorFeatureName, Implementation);
		}
	}

	FScopedPropertyAccessEditorUnavailable(const FScopedPropertyAccessEditorUnavailable&) = delete;
	FScopedPropertyAccessEditorUnavailable& operator=(const FScopedPropertyAccessEditorUnavailable&) = delete;

private:
	TArray<IModularFeature*> SavedImplementations;
};

/** Creates an empty anim blueprint in a transient package. Template anim BPs need no target skeleton. */
static UAnimBlueprint* CreateTransientTemplateAnimBlueprint()
{
	const FString PackageName = FString::Printf(TEXT("/Temp/AnimBlueprintPropertyAccessFixture_%s"), *FGuid::NewGuid().ToString(EGuidFormats::Digits));

	UPackage* Package = CreatePackage(*PackageName);
	Package->SetFlags(RF_Transient);

	UAnimBlueprintFactory* Factory = NewObject<UAnimBlueprintFactory>();
	Factory->ParentClass = UAnimInstance::StaticClass();
	Factory->bTemplate = true;

	return Cast<UAnimBlueprint>(Factory->FactoryCreateNew(
		UAnimBlueprint::StaticClass(),
		Package,
		*FPaths::GetBaseFilename(PackageName),
		RF_Transient | RF_Public,
		nullptr,
		GWarn));
}

} // namespace UE::Private::AnimBlueprintPropertyAccessTest

bool FAnimBlueprintCompilesWithoutPropertyAccessEditorTest::RunTest(const FString& Parameters)
{
	using namespace UE::Private::AnimBlueprintPropertyAccessTest;

	// The fixture removes the feature, so a pass proves nothing unless it was there to begin with.
	if (!TestTrue(TEXT("PropertyAccessEditor feature is registered before the test runs"), IModularFeatures::Get().IsModularFeatureAvailable(PropertyAccessEditorFeatureName)))
	{
		return false;
	}

	UAnimBlueprint* AnimBlueprint = CreateTransientTemplateAnimBlueprint();
	if (!TestNotNull(TEXT("Template anim blueprint created"), AnimBlueprint))
	{
		return false;
	}

	// The compiler requests this extension for every anim graph node, so reaching the crash needs
	// no property bindings at all. Assert it is present, or the compile below misses the code path.
	UAnimBlueprintExtension::RefreshExtensions(AnimBlueprint);
	if (!TestNotNull(TEXT("Anim blueprint hosts the property access extension"), UAnimBlueprintExtension::FindExtension<UAnimBlueprintExtension_PropertyAccess>(AnimBlueprint)))
	{
		return false;
	}

	// Compile once with the feature present. Comparing against this baseline keeps the assertion
	// below sensitive to the missing feature and nothing else.
	int32 BaselineNumErrors = 0;
	{
		FCompilerResultsLog BaselineLog;
		FKismetEditorUtilities::CompileBlueprint(AnimBlueprint, EBlueprintCompileOptions::SkipGarbageCollection, &BaselineLog);
		BaselineNumErrors = BaselineLog.NumErrors;

		TestNotNull(TEXT("Baseline compile produced a generated class"), AnimBlueprint->GeneratedClass.Get());
	}

	{
		FScopedPropertyAccessEditorUnavailable FeatureUnavailable;

		TestFalse(TEXT("PropertyAccessEditor feature is unavailable inside the scope"), IModularFeatures::Get().IsModularFeatureAvailable(PropertyAccessEditorFeatureName));

		// Before the fix this crashed with EXCEPTION_ACCESS_VIOLATION reading address 0 inside
		// UAnimBlueprintExtension_PropertyAccess::HandleStartCompilingClass.
		FCompilerResultsLog CompileLog;
		FKismetEditorUtilities::CompileBlueprint(AnimBlueprint, EBlueprintCompileOptions::SkipGarbageCollection, &CompileLog);

		TestEqual(TEXT("Compiling without the property access system adds no errors"), CompileLog.NumErrors, BaselineNumErrors);
		TestNotNull(TEXT("Compiling without the property access system produced a generated class"), AnimBlueprint->GeneratedClass.Get());
	}

	TestTrue(TEXT("PropertyAccessEditor feature is restored after the scope"), IModularFeatures::Get().IsModularFeatureAvailable(PropertyAccessEditorFeatureName));

	return true;
}

#endif // WITH_DEV_AUTOMATION_TESTS
