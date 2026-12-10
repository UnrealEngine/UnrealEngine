// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "MassUnloadingTestProcessors.h"
#include "MassUnloadingTestTypes.h"
#include "Mass/ExecutionContext.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(MassUnloadingTestProcessors)

//----------------------------------------------------------------------//
// UMassUnloadingTestAutoProcessor
//----------------------------------------------------------------------//
UMassUnloadingTestAutoProcessor::UMassUnloadingTestAutoProcessor()
	: EntityQuery(*this)
{
#if WITH_EDITORONLY_DATA
	// test-only processor, keep it out of the Mass settings UI
	bCanShowUpInSettings = false;
#endif // WITH_EDITORONLY_DATA
	ExecutionFlags = int32(EProcessorExecutionFlags::All);
	// bAutoRegisterWithProcessingPhases deliberately left at its default (true): this class exists
	// to exercise the auto-registration path for a module loaded at runtime.
}

void UMassUnloadingTestAutoProcessor::ConfigureQueries(const TSharedRef<FMassEntityManager>&)
{
	EntityQuery.AddRequirement<FMassUnloadingTestFragment_Int>(EMassFragmentAccess::ReadWrite);
}

void UMassUnloadingTestAutoProcessor::Execute(FMassEntityManager&, FMassExecutionContext& Context)
{
	EntityQuery.ForEachEntityChunk(Context, [](FMassExecutionContext& Context)
		{
			const TArrayView<FMassUnloadingTestFragment_Int> Ints = Context.GetMutableFragmentView<FMassUnloadingTestFragment_Int>();
			for (FMassUnloadingTestFragment_Int& Fragment : Ints)
			{
				++Fragment.Value;
			}
		});
}

//----------------------------------------------------------------------//
// UMassUnloadingTestDynamicProcessor
//----------------------------------------------------------------------//
UMassUnloadingTestDynamicProcessor::UMassUnloadingTestDynamicProcessor()
	: EntityQuery(*this)
{
#if WITH_EDITORONLY_DATA
	// test-only processor, keep it out of the Mass settings UI
	bCanShowUpInSettings = false;
#endif // WITH_EDITORONLY_DATA
	ExecutionFlags = int32(EProcessorExecutionFlags::All);
	// never auto-added to the processing phases; tests register instances dynamically
	bAutoRegisterWithProcessingPhases = false;
}

void UMassUnloadingTestDynamicProcessor::ConfigureQueries(const TSharedRef<FMassEntityManager>&)
{
	EntityQuery.AddRequirement<FMassUnloadingTestFragment_Int>(EMassFragmentAccess::ReadWrite);
}

void UMassUnloadingTestDynamicProcessor::Execute(FMassEntityManager&, FMassExecutionContext& Context)
{
	EntityQuery.ForEachEntityChunk(Context, [](FMassExecutionContext& Context)
		{
			const TArrayView<FMassUnloadingTestFragment_Int> Ints = Context.GetMutableFragmentView<FMassUnloadingTestFragment_Int>();
			for (FMassUnloadingTestFragment_Int& Fragment : Ints)
			{
				++Fragment.Value;
			}
		});
}

//----------------------------------------------------------------------//
// UMassUnloadingTestObserver
//----------------------------------------------------------------------//
UMassUnloadingTestObserver::UMassUnloadingTestObserver()
	: EntityQuery(*this)
{
#if WITH_EDITORONLY_DATA
	// test-only processor, keep it out of the Mass settings UI
	bCanShowUpInSettings = false;
#endif // WITH_EDITORONLY_DATA
	ExecutionFlags = int32(EProcessorExecutionFlags::All);
	// bAutoRegisterWithObserverRegistry deliberately left at its default (true): this class exists
	// to exercise the observer auto-registration path for a module loaded at runtime.
	ObservedTypes.Add(FMassUnloadingTestFragment_Int::StaticStruct());
	ObservedOperations = EMassObservedOperationFlags::Add;
}

void UMassUnloadingTestObserver::ConfigureQueries(const TSharedRef<FMassEntityManager>&)
{
	EntityQuery.AddRequirement<FMassUnloadingTestFragment_Int>(EMassFragmentAccess::ReadWrite);
}

void UMassUnloadingTestObserver::Execute(FMassEntityManager&, FMassExecutionContext& Context)
{
	EntityQuery.ForEachEntityChunk(Context, [](FMassExecutionContext& Context)
		{
			const TArrayView<FMassUnloadingTestFragment_Int> Ints = Context.GetMutableFragmentView<FMassUnloadingTestFragment_Int>();
			for (FMassUnloadingTestFragment_Int& Fragment : Ints)
			{
				Fragment.Value = ObservedAddValue;
			}
		});
}
