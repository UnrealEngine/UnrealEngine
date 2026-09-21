// Copyright Epic Games, Inc. All Rights Reserved.

#include "Tests/InterfaceToolsetTest.h"

#include "Logging/LogVerbosity.h"
#include "Misc/AutomationTest.h"
#include "Misc/ScopeExit.h"
#include "UObject/Class.h"
#include "UObject/Object.h"
#include "UObject/StrongObjectPtr.h"
#include "UObject/UnrealType.h"
#include "UObject/UObjectGlobals.h"

#include "AsyncFunctionResult/AsyncFunctionResultString.h"
#include "ToolsetRegistry/ToolsetDefinition.h"
#include "ToolsetRegistry/UToolsetRegistry.h"
#include "Tests/ToolsetRegistryTestFlags.h"

// Outside the automation guard because UHT emits the exec thunks and vtable entries for these
// members in every configuration. Compiling the bodies out leaves the references with nothing to
// resolve against wherever WITH_DEV_AUTOMATION_TESTS is 0, such as a cooked Shipping editor.
int32 UInterfaceOnlyToolset::GetInterfaceOnlyValue()
{
	return 42;
}

TWeakObjectPtr<UInstanceDispatchToolset> UInstanceDispatchToolset::TargetOverride;

int32 UInstanceDispatchToolset::Increment()
{
	return ++CallCount;
}

int32 UBadNonStaticToolset::NotStatic()
{
	return 0;
}

#if WITH_DEV_AUTOMATION_TESTS

// What GetToolsetClassName renders for a class in /Script/ToolsetRegistryEditor: "<Module>.<Class>"
// with UClass::GetName having already dropped the U prefix. Spelled out rather than computed
// because FFunctionLibraryToolset lives in ToolsetRegistry/Private and is unreachable from here.
// A bare pointer so the spec's lambdas can name it without a capture.
static const TCHAR* const InstanceDispatchToolsetName =
	TEXT("ToolsetRegistryEditor.InstanceDispatchToolset");

BEGIN_DEFINE_SPEC(FToolsetProviderSpec,
	"AIAssistant.ToolsetRegistry.ToolsetProvider",
	ToolsetRegistryTest::Flags)
END_DEFINE_SPEC(FToolsetProviderSpec)

void FToolsetProviderSpec::Define()
{
	Describe(TEXT("RegisterToolsetClass"), [this]
		{
			It(TEXT("refuses to register a class that does not implement the interface."), [this]()
				{
					AddExpectedError(TEXT("does not implement IToolsetProvider"),
						EAutomationExpectedErrorFlags::Contains, 1);
					UToolsetRegistry::RegisterToolsetClass(UObject::StaticClass());
					TestFalse("NotRegistered",
						UToolsetRegistry::IsToolsetRegistered(TEXT("CoreUObject.Object")));
				});
		});

	Describe(TEXT("An interface-only toolset"), [this]()
		{
			AfterEach([this]()
				{
					UToolsetRegistry::UnregisterToolsetClass(UInterfaceOnlyToolset::StaticClass());
				});

			It(TEXT("registers."), [this]()
				{
					UToolsetRegistry::RegisterToolsetClass(UInterfaceOnlyToolset::StaticClass());
					TestTrue("Registered",
						UToolsetRegistry::IsToolsetClassRegistered(UInterfaceOnlyToolset::StaticClass()));
				});

			It(TEXT("reports the version from its interface override."), [this]()
				{
					UToolsetRegistry::RegisterToolsetClass(UInterfaceOnlyToolset::StaticClass());
					const FString Schema =
						UToolsetRegistry::GetToolsetJsonSchema(UInterfaceOnlyToolset::StaticClass());
					TestTrue("VersionInSchema", Schema.Contains(TEXT("\"9.9\"")));
				});

			It(TEXT("exposes its AICallable tool in the schema."), [this]()
				{
					UToolsetRegistry::RegisterToolsetClass(UInterfaceOnlyToolset::StaticClass());
					const FString Schema =
						UToolsetRegistry::GetToolsetJsonSchema(UInterfaceOnlyToolset::StaticClass());
					TestTrue("ToolInSchema", Schema.Contains(TEXT("GetInterfaceOnlyValue")));
				});

			It(TEXT("is admitted by ImplementsInterface where IsChildOf would miss it."), [this]()
				{
					// PluginManifestBaker.cpp and UnrealConsoleStartup.cpp are not reachable from this
					// module (one needs a real IPlugin owning the class, the other is startup code with
					// no test seam), so this does not exercise either production sweep. It pins the one
					// thing the predicate swap in both of them depends on: ImplementsInterface admits an
					// interface-only class that IsChildOf would have missed, while still admitting the
					// classic UToolsetDefinition base so existing toolsets are not dropped by the swap.
					TestTrue("NewPredicateAdmitsInterfaceOnly",
						UInterfaceOnlyToolset::StaticClass()->ImplementsInterface(
							UToolsetProvider::StaticClass()));
					TestFalse("OldPredicateWouldHaveMissedIt",
						UInterfaceOnlyToolset::StaticClass()->IsChildOf(UToolsetDefinition::StaticClass()));
					TestTrue("NewPredicateStillAdmitsClassicBase",
						UToolsetDefinition::StaticClass()->ImplementsInterface(
							UToolsetProvider::StaticClass()));
				});
		});

	Describe(TEXT("An instance-dispatch toolset"), [this]()
		{
			It(TEXT("runs its tool on the resolved instance, not the CDO."), [this]()
				{
					TStrongObjectPtr<UInstanceDispatchToolset> Target(
						NewObject<UInstanceDispatchToolset>());
					UInstanceDispatchToolset::TargetOverride = Target.Get();
					ON_SCOPE_EXIT
					{
						UToolsetRegistry::UnregisterToolsetClass(
							UInstanceDispatchToolset::StaticClass());
						UInstanceDispatchToolset::TargetOverride = nullptr;
					};

					UToolsetRegistry::RegisterToolsetClass(UInstanceDispatchToolset::StaticClass());
					TestTrue("Registered", UToolsetRegistry::IsToolsetClassRegistered(
						UInstanceDispatchToolset::StaticClass()));

					// Two calls, so the assertion distinguishes "reached the instance" from
					// "reached a fresh object each time".
					UAsyncFunctionResultString* First = UToolsetRegistry::ExecuteTool(
						InstanceDispatchToolsetName, TEXT("Increment"), TEXT("{}"));
					UAsyncFunctionResultString* Second = UToolsetRegistry::ExecuteTool(
						InstanceDispatchToolsetName, TEXT("Increment"), TEXT("{}"));

					// Increment returns int32, not a UAsyncFunctionResult, so the whole path
					// resolves inline. Asserting that here turns a regression to an async path
					// into a clear failure rather than a confusing count of 0.
					TestTrue("FirstCompletedInline", First->bIsComplete);
					TestTrue("SecondCompletedInline", Second->bIsComplete);
					TestEqual(TEXT("FirstSucceeded"), First->Error, FString());
					TestEqual(TEXT("SecondSucceeded"), Second->Error, FString());

					TestEqual("InstanceMutated", Target->CallCount, 2);
					TestEqual("CdoUntouched",
						GetDefault<UInstanceDispatchToolset>()->CallCount, 0);
				});

			It(TEXT("rebinds to an instance that only appears after registration."), [this]()
				{
					// A subsystem that is not up yet when the toolset registers. Nothing notifies
					// the registry when it arrives, so the first call has to notice the identity
					// change and rebuild its tool calls.
					UInstanceDispatchToolset::TargetOverride = nullptr;
					ON_SCOPE_EXIT
					{
						UToolsetRegistry::UnregisterToolsetClass(
							UInstanceDispatchToolset::StaticClass());
						UInstanceDispatchToolset::TargetOverride = nullptr;
					};

					UToolsetRegistry::RegisterToolsetClass(UInstanceDispatchToolset::StaticClass());
					TestTrue("Registered", UToolsetRegistry::IsToolsetClassRegistered(
						UInstanceDispatchToolset::StaticClass()));

					TStrongObjectPtr<UInstanceDispatchToolset> Target(
						NewObject<UInstanceDispatchToolset>());
					UInstanceDispatchToolset::TargetOverride = Target.Get();

					UAsyncFunctionResultString* Result = UToolsetRegistry::ExecuteTool(
						InstanceDispatchToolsetName, TEXT("Increment"), TEXT("{}"));

					TestEqual(TEXT("Succeeded"), Result->Error, FString());
					TestEqual("LateInstanceMutated", Target->CallCount, 1);
				});

			It(TEXT("fails the call with a diagnostic when the target is unresolved."), [this]()
				{
					UInstanceDispatchToolset::TargetOverride = nullptr;
					ON_SCOPE_EXIT
					{
						UToolsetRegistry::UnregisterToolsetClass(
							UInstanceDispatchToolset::StaticClass());
					};

					UToolsetRegistry::RegisterToolsetClass(UInstanceDispatchToolset::StaticClass());
					UAsyncFunctionResultString* Result = UToolsetRegistry::ExecuteTool(
						InstanceDispatchToolsetName, TEXT("Increment"), TEXT("{}"));

					TestTrue("Errored", !Result->Error.IsEmpty());
					TestTrue("NamesTheClass",
						Result->Error.Contains(TEXT("InstanceDispatchToolset")));
				});
		});

	Describe(TEXT("The bake rule for non-static tools"), [this]()
		{
			It(TEXT("rejects a non-static tool that did not opt into instance dispatch."), [this]()
				{
					AddExpectedError(TEXT("does not opt into instance dispatch"),
						EAutomationExpectedErrorFlags::Contains, 1);
					AddExpectedMessage(TEXT("invalid tool list"), ELogVerbosity::Warning,
						EAutomationExpectedMessageFlags::Contains, 1);
					UToolsetRegistry::RegisterToolsetClass(UBadNonStaticToolset::StaticClass());
					TestFalse("NotRegistered", UToolsetRegistry::IsToolsetClassRegistered(
						UBadNonStaticToolset::StaticClass()));
				});
		});

	Describe(TEXT("The class picker filter on the registry's toolset-class parameters"), [this]()
		{
			It(TEXT("is carried by the parameter and names a live interface."), [this]()
				{
					// UK2Node_CallFunction::GetPinMetaData takes function-level metadata only when
					// its value equals the pin name, so MustImplement in a UFUNCTION meta block
					// never reaches SGraphPinClass and the picker offers every UObject subclass.
					// Reading it off the parameter property is reading what the pin reads.
					static const TCHAR* const ClassParamFunctions[] = {
						TEXT("RegisterToolsetClass"),
						TEXT("UnregisterToolsetClass"),
						TEXT("IsToolsetClassRegistered"),
						TEXT("GetToolsetJsonSchema") };

					for (const TCHAR* const FunctionName : ClassParamFunctions)
					{
						UFunction* Function =
							UToolsetRegistry::StaticClass()->FindFunctionByName(FName(FunctionName));
						if (!TestNotNull(FunctionName, Function))
						{
							continue;
						}

						FProperty* Param = Function->FindPropertyByName(TEXT("InToolsetClass"));
						if (!TestNotNull(
							*FString::Printf(TEXT("%s.InToolsetClass"), FunctionName), Param))
						{
							continue;
						}

						const FString Filter = Param->GetMetaData(TEXT("MustImplement"));
						TestEqual(*FString::Printf(TEXT("%s filter"), FunctionName), Filter,
							FString(TEXT("/Script/ToolsetCore.ToolsetProvider")));

						// A path that stopped resolving would leave the picker just as unfiltered,
						// and just as quietly.
						TestTrue(*FString::Printf(TEXT("%s resolves"), FunctionName),
							UClass::TryFindTypeSlow<UClass>(Filter) ==
								UToolsetProvider::StaticClass());
					}
				});
		});
}

#endif  // WITH_DEV_AUTOMATION_TESTS
