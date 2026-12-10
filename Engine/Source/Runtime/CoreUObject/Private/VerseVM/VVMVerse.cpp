// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "VerseVM/VVMVerse.h"
#include "AutoRTFM.h"
#include "AutoRTFM/Defines.h"
#include "Containers/VersePath.h"
#include "CoreGlobals.h"
#include "UObject/Stack.h"
#include "UObject/VerseValueProperty.h"
#include "Verse/VersePathRegistry.h"
#include "VerseVM/Inline/VVMContextImplInline.h"
#include "VerseVM/VVMCoroutine.h"
#include "VerseVM/VVMEmergentTypeCreator.h"
#include "VerseVM/VVMExecutionContext.h"
#include "VerseVM/VVMFalse.h"
#include "VerseVM/VVMFrame.h"
#include "VerseVM/VVMGlobalProgram.h"
#include "VerseVM/VVMHeap.h"
#include "VerseVM/VVMIntrinsics.h"
#include "VerseVM/VVMTask.h"
#include "VerseVM/VVMVerseClass.h"
#include "VerseVM/VVMVerseEnum.h"
#include "VerseVM/VVMVerseFunction.h"
#include "VerseVM/VVMVerseStruct.h"
#include "VerseVM/VVMWeakCellMap.h"

namespace Verse
{

namespace Private
{
IEngineEnvironment* GEngineEnvironment = nullptr;
bool GIsStarted = false;
}

#if WITH_VERSE_VM || defined(__INTELLISENSE__)
void VerseVM::Startup()
{
	AutoRTFM::UnreachableIfClosed("#jira SOL-8415");

	FHeap::Initialize();
	FRunningContext Context = FRunningContextPromise{};

	VCell::InitializeGlobals(Context);

	VEmergentTypeCreator::Initialize(Context);
	VFalse::InitializeGlobals(Context);

	VVoidType::Initialize(Context);
	VAnyType::Initialize(Context);
	VComparableType::Initialize(Context);
	VLogicType::Initialize(Context);
	VRationalType::Initialize(Context);
	VChar8Type::Initialize(Context);
	VChar32Type::Initialize(Context);
	VRangeType::Initialize(Context);
	VReferenceType::Initialize(Context);
	VFunctionType::Initialize(Context);
	VPersistableType::Initialize(Context);

	VHeapFrame::InitializeGlobals(Context);
	VTask::InitializeGlobals(Context);
	VTask::BindStructTrivial(Context);

#if UE_AUTORTFM || defined(__INTELLISENSE__)
	AutoRTFM::ForTheRuntime::SetAutoRTFMRuntime(AutoRTFM::ForTheRuntime::EAutoRTFMEnabledState::AutoRTFM_EnabledByDefault);
#endif

	// Register our property types
	FVCellProperty::StaticClass();
	FVValueProperty::StaticClass();
	FVRestValueProperty::StaticClass();

#if WITH_EDITOR
	// Only the cooker asks for the package of a cell. Leaving the map out elsewhere lets GC tests ignore it.
	// Decided once, here, before the intrinsics, whose cells are the first to be recorded.
	if (IsRunningCookCommandlet())
	{
		FContextImpl::CreateCellToPackage(Context);
	}
#endif

	if (!GlobalProgram)
	{
		GlobalProgram.Set(Context, &VProgram::New(Context, 32));
		VIntrinsics::Initialize(Context);
	}

#if !WITH_VERSE_BPVM && WITH_VERSE_CALL_USE_AFTER_FREE_CHECK
	// Created here so that no thread creates it lazily; TVerseCall only adds to it and looks it up, under the map's lock.
	if (!GlobalValidVerseCallRegistry)
	{
		GlobalValidVerseCallRegistry.Set(Context, &VWeakCellMap::New(Context));
	}
#endif

	Private::GIsStarted = true;
}

void VerseVM::Shutdown()
{
	AutoRTFM::UnreachableIfClosed("#jira SOL-8415");

	Private::GIsStarted = false;

	FHeap::Deinitialize();
}

bool VerseVM::IsStarted()
{
	return Private::GIsStarted;
}

#endif // WITH_VERSE_VM || defined(__INTELLISENSE__)

void StartupRuntime()
{
#if WITH_VERSE_VM || defined(__INTELLISENSE__)
	VerseVM::Startup();
#else
	::verse::FExecutionContext::Create();
#endif
}

void ShutdownRuntime()
{
#if WITH_VERSE_VM || defined(__INTELLISENSE__)
	VerseVM::Shutdown();
#endif
}

IEngineEnvironment* VerseVM::GetEngineEnvironment()
{
	return Private::GEngineEnvironment;
}

void VerseVM::SetEngineEnvironment(IEngineEnvironment* Environment)
{
	ensure(Environment == nullptr || Private::GEngineEnvironment == nullptr);
	Private::GEngineEnvironment = Environment;
}

bool VerseVM::CanCallerAccessEpicInternal(int32 CallerDepth)
{
	bool bCanAccess = false;
	UE_AUTORTFM_OPEN
	{
		bool bIsNativeCaller = false;
#if WITH_VERSE_VM
		FRunningContext Context = FRunningContextPromise();
		const VProcedure* Caller = Context.ResolveCaller(CallerDepth, bIsNativeCaller);
#else
		const UVerseFunction* Caller = FFrame::ResolveVerseCaller(CallerDepth, bIsNativeCaller);
#endif
		bCanAccess = bIsNativeCaller || (Caller && Caller->CanAccessEpicInternal());
	};
	return bCanAccess;
}

UE::Core::FWeakVersePath VerseVM::GetCallerVersePath(int32 CallerDepth)
{
	UE::Core::FWeakVersePath CallerPath = UE::Core::InvalidVersePathHandle;
	UE_AUTORTFM_OPEN
	{
		bool bIsNativeCaller = false;
#if WITH_VERSE_VM
		FRunningContext Context = FRunningContextPromise();
		if (const VProcedure* Caller = Context.ResolveCaller(CallerDepth, bIsNativeCaller))
		{
			CallerPath = Caller->VersePathData.GetWeakVersePath();
		}
#else
		if (const UVerseFunction* Caller = FFrame::ResolveVerseCaller(CallerDepth, bIsNativeCaller))
		{
			CallerPath = Caller->GetWeakVersePath();

			// If the caller is empty, we are likely dealing with a lambda, so inherit the owning class' path. 
			if (!CallerPath.IsValidHandle())
			{
				if (const UVerseClass* OwnerClass = Cast<UVerseClass>(Caller->GetOwnerClass()))
				{
					CallerPath = OwnerClass->GetWeakVersePath();
				}
			}
		}
#endif
	};
	return CallerPath;
}

bool VerseVM::IsUHTGeneratedVerseVNIObject(UObject* Object)
{
	if (Object == nullptr)
	{
		return false;
	}
	else if (UVerseClass* VerseClass = Cast<UVerseClass>(Object))
	{
		return VerseClass->IsUHTNative();
	}
	else if (UVerseStruct* VerseStruct = Cast<UVerseStruct>(Object))
	{
		return VerseStruct->IsUHTNative();
	}
	else if (UVerseEnum* VerseEnum = Cast<UVerseEnum>(Object))
	{
		return VerseEnum->IsUHTNative();
	}
	else
	{
		return false;
	}
}

} // namespace Verse
