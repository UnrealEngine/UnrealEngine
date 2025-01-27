// Copyright Epic Games, Inc. All Rights Reserved.

#include "VerseVM/VVMVerse.h"
#include "AutoRTFM/AutoRTFM.h"
#include "UObject/VerseValueProperty.h"
#include "VerseVM/VVMEmergentTypeCreator.h"
#include "VerseVM/VVMFalse.h"
#include "VerseVM/VVMFrame.h"
#include "VerseVM/VVMGlobalProgram.h"
#include "VerseVM/VVMHeap.h"
#include "VerseVM/VVMIntrinsics.h"
#include "VerseVM/VVMTask.h"
#include "VerseVM/VVMVerseClass.h"
#include "VerseVM/VVMVerseEnum.h"
#include "VerseVM/VVMVerseStruct.h"

namespace Verse
{

namespace Private
{
IEngineEnvironment* GEngineEnvironment = nullptr;
}

#if WITH_VERSE_VM || defined(__INTELLISENSE__)
void VerseVM::Startup()
{
	Verse::FHeap::Initialize();
	Verse::FRunningContext Context = Verse::FRunningContextPromise{};

	Verse::VEmergentTypeCreator::Initialize(Context);
	Verse::VFalse::InitializeGlobals(Context);
	Verse::VFrame::InitializeGlobals(Context);
	Verse::VTask::InitializeGlobals(Context);
	Verse::VTask::BindStructTrivial(Context);

	// VerseVM requires RTFM enabled
#if UE_AUTORTFM || defined(__INTELLISENSE__)
	AutoRTFM::ForTheRuntime::SetAutoRTFMRuntime(AutoRTFM::ForTheRuntime::EAutoRTFMEnabledState::AutoRTFM_Enabled);
#endif

	// Register our property types
	FVCellProperty::StaticClass();
	FVValueProperty::StaticClass();
	FVRestValueProperty::StaticClass();

	if (!Verse::GlobalProgram)
	{
		GlobalProgram.Set(Context, &VProgram::New(Context, 32));
		VIntrinsics::Initialize(Context);
	}
}

void VerseVM::Shutdown()
{
	FHeap::Deinitialize();
}
#endif // WITH_VERSE_VM || defined(__INTELLISENSE__)

IEngineEnvironment* VerseVM::GetEngineEnvironment()
{
	return Private::GEngineEnvironment;
}

void VerseVM::SetEngineEnvironment(IEngineEnvironment* Environment)
{
	ensure(Environment == nullptr || Private::GEngineEnvironment == nullptr);
	Private::GEngineEnvironment = Environment;
}

bool VerseVM::IsUHTGeneratedVerseVNIObject(UObject* Object)
{
	if (UVerseClass* VerseClass = Cast<UVerseClass>(Object))
	{
		return (VerseClass->SolClassFlags & VCLASS_UHTNative) != 0;
	}
	else if (UVerseStruct* VerseStruct = Cast<UVerseStruct>(Object))
	{
		return (VerseStruct->VerseClassFlags & VCLASS_UHTNative) != 0;
	}
	else if (UVerseEnum* VerseEnum = Cast<UVerseEnum>(Object))
	{
		return EnumHasAnyFlags(VerseEnum->VerseEnumFlags, EVerseEnumFlags::UHTNative);
	}
	else
	{
		return false;
	}
}

} // namespace Verse
