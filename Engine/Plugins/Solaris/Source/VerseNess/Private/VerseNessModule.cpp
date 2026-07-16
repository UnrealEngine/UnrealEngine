// Copyright Epic Games, Inc. All Rights Reserved.

#include "VerseNessModule.h"
#include "VerseNessBindings.h"
#include "Modules/ModuleManager.h"
#include "Templates/UniquePtr.h"

IMPLEMENT_MODULE(FVerseNessModule, VerseNess);

namespace UE::Ness
{

// Mirrors FNessBindingScope in NessUObjectBindings.cpp, but for the
// Verse-specific types that cannot live in the licensee-accessible NessUObject module.
struct FVerseNessBindingScope
{
	FVerseNessBindingScope()
		: ReferencePropertyValue(GUE.Structs.ReferencePropertyValue)
		, DynamicallyTypedValue(GUE.Structs.DynamicallyTypedValue)
	{}

	TScopedStructBinding<FReferencePropertyValue, FDefaultRuntime>		ReferencePropertyValue;
	TScopedStructBinding<::UE::FDynamicallyTypedValue, FDefaultRuntime>	DynamicallyTypedValue;
	FVerseRuntimeTypeBindingScope										VerseRuntimeTypes;
};

} // namespace UE::Ness

static TUniquePtr<UE::Ness::FVerseNessBindingScope> VerseBindingScope = nullptr;

void FVerseNessModule::StartupModule()
{
	VerseBindingScope = MakeUnique<UE::Ness::FVerseNessBindingScope>();
}

void FVerseNessModule::ShutdownModule()
{
	VerseBindingScope.Reset();
}
