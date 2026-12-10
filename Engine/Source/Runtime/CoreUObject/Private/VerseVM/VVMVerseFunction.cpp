// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "VerseVM/VVMVerseFunction.h"

#include "HAL/IConsoleManager.h"
#include "Misc/VersePath.h"
#include "Verse/VersePathRegistry.h"
#include "VerseVM/Inline/VVMEnterVMInline.h"
#include "VerseVM/VVMNativeRef.h"
#include "VerseVM/VVMUHTNativeLoader.h"
#include "VerseVM/VVMVerseClass.h"

#if WITH_VERSE_BPVM
#include "UObject/Stack.h"
#include "VerseVM/VVMPackageName.h"
#endif

#if WITH_EDITOR
#include "Cooker/CookEvents.h"
#include "Interfaces/ITargetPlatform.h"
#include "Misc/DataDrivenPlatformInfoRegistry.h"
#include "UObject/UnrealType.h"
#endif

#include UE_INLINE_GENERATED_CPP_BY_NAME(VVMVerseFunction)

const FTopLevelAssetPath UVerseFunction::VerseFunctionTopLevelAssetPath(FName("/Script/CoreUObject"), FName("VerseFunction"));

#if WITH_EDITOR
static int32 GStripInitCDOFromClientCooks = 1;
static FAutoConsoleVariableRef CVarStripInitCDOFromClientCooks(
	TEXT("Verse.StripInitCDOFromClientCooks"),
	GStripInitCDOFromClientCooks,
	TEXT("Exclude $InitCDO functions from client cooks. 0: off, 1: clients other than Windows and Linux, 2: all clients (Windows and Linux client cooks are shared with the cooked editor)."));

static int32 GStripServerOnlyBytecodeFromClientCooks = 1;
static FAutoConsoleVariableRef CVarStripServerOnlyBytecodeFromClientCooks(
	TEXT("Verse.StripServerOnlyBytecodeFromClientCooks"),
	GStripServerOnlyBytecodeFromClientCooks,
	TEXT("Cook Verse functions that cannot run on clients without their bytecode, locals and debug data in client cooks. 0: off, 1: clients other than Windows and Linux, 2: all clients (Windows and Linux client cooks are shared with the cooked editor)."));

namespace
{
bool IsStrippedClientCook(const ITargetPlatform* TargetPlatform, int32 StripMode)
{
	// Windows and Linux client cooks are also the base of the cooked editor on those platforms.
	static const FName WindowsPlatformName(TEXT("Windows"));
	static const FName LinuxPlatformName(TEXT("Linux"));
	const FName IniPlatformName = TargetPlatform->GetPlatformInfo().IniPlatformName;
	return StripMode > 0
		&& !TargetPlatform->IsServerOnly()
		&& !TargetPlatform->AllowsEditorObjects()
		&& (StripMode > 1 || (IniPlatformName != WindowsPlatformName && IniPlatformName != LinuxPlatformName));
}
} // namespace
#endif

void UVerseFunction::SetVersePathRegistryPayloadAndPath(UE::VersePathRegistry::UVersePathRegistryPayload* Registry, const UE::Core::FStrongVersePath& VersePath)
{
	VersePathData.SetVersePathRegistryPayloadAndPath(Registry, VersePath);
}

#if WITH_VERSE_VM || defined(__INTELLISENSE__)
namespace
{
// In the VM config a function's registered path lives on its VProcedure/VNativeProcedure cell (reached through the callee
// VFunction). This UObject's own FVersePathData is only stamped on the BPVM path. Returns the cell's path data, or null.
Verse::FVersePathData* GetCalleeVersePathData(const Verse::TWriteBarrier<Verse::VFunction>& Callee)
{
	if (Verse::VFunction* Function = Callee.Get())
	{
		Verse::VValue Procedure = Function->Procedure.Get();
		if (Verse::VProcedure* Proc = Procedure.DynamicCast<Verse::VProcedure>())
		{
			return &Proc->VersePathData;
		}
		if (Verse::VNativeProcedure* NativeProc = Procedure.DynamicCast<Verse::VNativeProcedure>())
		{
			return &NativeProc->VersePathData;
		}
	}
	return nullptr;
}
} // namespace
#endif

UE::Core::FWeakVersePath UVerseFunction::GetWeakVersePath() const
{
#if WITH_VERSE_VM || defined(__INTELLISENSE__)
	if (Verse::FVersePathData* CellData = GetCalleeVersePathData(Callee))
	{
		return CellData->GetWeakVersePath();
	}
#endif
	return VersePathData.GetWeakVersePath();
}

UE::VersePathRegistry::FPathHandle UVerseFunction::GetVersePathHandle() const
{
#if WITH_VERSE_VM || defined(__INTELLISENSE__)
	if (Verse::FVersePathData* CellData = GetCalleeVersePathData(Callee))
	{
		return CellData->GetVersePathHandle();
	}
#endif
	return VersePathData.GetVersePathHandle();
}

#if WITH_VERSE_BPVM
// Walks the thread-local tracking chain (which, unlike PreviousFrame, crosses C++<->VM boundaries during `ProcessEvent()`)
AUTORTFM_DISABLE UVerseFunction* FFrame::ResolveVerseCaller(int32 CallerDepth, bool& bOutIsNativeCaller)
{
	check(CallerDepth >= 1);

	bOutIsNativeCaller = false;
	int32 Depth = 0;
	for (const FFrame* Frame = FFrame::GetThreadLocalTopStackFrame(); Frame; Frame = Frame->PreviousTrackingFrame)
	{
		// Surface a separate native entry only when CurrentNativeFunction is a native other than the frame's own function; if they're equal it's already the Node entry below.
		if (Frame->CurrentNativeFunction && Frame->CurrentNativeFunction != Frame->Node)
		{
			if (Depth == CallerDepth)
			{
				// stack-walk boundary (e.g. Signal resuming a task). BPVM cannot continue past it to a Verse caller so there is no caller to resolve
				return nullptr;
			}
			++Depth;
		}

		if (Depth == CallerDepth)
		{
			if (UVerseFunction* VerseFunction = Cast<UVerseFunction>(Frame->Node))
			{
				return VerseFunction;
			}
			if (Frame->Node)
			{
				bOutIsNativeCaller = true;
			}
			return nullptr;
		}
		++Depth;
	}
	return nullptr;
}
#endif

UVerseFunction::UVerseFunction(const FObjectInitializer& ObjectInitializer)
	: Super(ObjectInitializer)
{
}

UVerseFunction::UVerseFunction(const FObjectInitializer& ObjectInitializer, UFunction* InSuperFunction, EFunctionFlags InFunctionFlags, SIZE_T ParamsSize)
	: Super(ObjectInitializer, InSuperFunction, InFunctionFlags, ParamsSize)
{
}

bool UVerseFunction::NeedsLoadForTargetPlatform(const ITargetPlatform* TargetPlatform) const
{
#if WITH_EDITOR
	// $InitCDO only runs while the Verse compiler builds the CDO, and clients never compile Verse.
	// Servers and editors compile against loaded classes, which requires $InitCDO to exist on them.
	if (GetFName() == UVerseClass::InitCDOFunctionName && IsStrippedClientCook(TargetPlatform, GStripInitCDOFromClientCooks))
	{
		return false;
	}
#endif
	return Super::NeedsLoadForTargetPlatform(TargetPlatform);
}

#if WITH_EDITOR
bool UVerseFunction::HasScriptInCook(const ITargetPlatform* TargetPlatform) const
{
	return NeedsLoadForTargetPlatform(TargetPlatform)
		&& !(EnumHasAnyFlags(VerseFunctionFlags, EVerseFunctionFlags::CannotRunOnClient)
			 && IsStrippedClientCook(TargetPlatform, GStripServerOnlyBytecodeFromClientCooks));
}

void UVerseFunction::OnCookEvent(UE::Cook::ECookEvent CookEvent, UE::Cook::FCookEventContext& CookContext)
{
	using namespace UE::Cook;
	if (CookEvent == ECookEvent::NeedsCook)
	{
		// NeedsLoadForTargetPlatform depends on the function's name if the platform strips $InitCDO.
		if (CookContext.GetNeedsCook() == ENeedsCook::Unspecified && !CookContext.GetTargetObject()
			&& IsStrippedClientCook(CookContext.GetTargetPlatform(), GStripInitCDOFromClientCooks))
		{
			CookContext.SetNeedsCook(ENeedsCook::NeedsInstanceData);
			return;
		}
	}
	Super::OnCookEvent(CookEvent, CookContext);
}
#endif

void UVerseFunction::Serialize(FArchive& Ar)
{
	using namespace UE::CoreUObject::Private;

	// Capture the UHT native state of the function before reading the flags.
	// We do this to catch the unlikely (and probably won't happen) case of
	// a UHT native function being loaded into a freshly allocated instance.
	bool bWasUHTNative = IsUHTNative();
	Ar << VerseFunctionFlags;

	// Loading of UHT native functions is a bit tricky.  Unlike with UVerseClass, we check
	// that the owner is UHT native and not the function itself.  The owning UVerseClass can
	// contain both UHT native and verse compiler generated functions.
	if (IsUHTNativeLoad(this, Ar))
	{
		FirstPropertyToInit = nullptr;
		ScriptAndPropertyObjectReferences.Empty();
		Script.Empty();

		// If the function isn't UHT native, then first make sure the properties are reset
		// before loading the function normally.
		if (!bWasUHTNative)
		{
			DestroyChildPropertiesAndResetPropertyLinks();
			Super::Serialize(Ar);
		}

		// Otherwise if the function is UHT native, then we do the specialized serialization
		// for cooked UHT native types.
		else
		{
			FSetUHTNativeLoadSerializeContext SetSerializeContext(this);
			Super::Serialize(Ar);
		}
	}
	else
	{
#if WITH_EDITOR
		// Keeps the function and its signature for reflection; only the never executed body and its locals are dropped.
		const ITargetPlatform* CookingTarget = Ar.CookingTarget();
		const bool bStripBody = CookingTarget && !HasScriptInCook(CookingTarget);
		TArray<uint8> StrippedScript;
		FField** LocalsLink = &ChildProperties;
		FField* StrippedLocals = nullptr;
		if (bStripBody)
		{
			StrippedScript = MoveTemp(Script);
			// A UFunction lists its parameters first, then its locals: cutting after the last CPF_Parm keeps the signature and its
			// offsets, and drops only the locals and temporaries the stripped bytecode used.
			for (FField* Field = ChildProperties; Field; Field = Field->Next)
			{
				const FProperty* Property = CastField<FProperty>(Field);
				if (!Property || Property->HasAnyPropertyFlags(CPF_Parm))
				{
					LocalsLink = &Field->Next;
				}
			}
			StrippedLocals = *LocalsLink;
			*LocalsLink = nullptr;
		}
#endif
		Super::Serialize(Ar);
#if WITH_EDITOR
		if (bStripBody)
		{
			Script = MoveTemp(StrippedScript);
			*LocalsLink = StrippedLocals;
		}
#endif
	}

	Ar << AlternateName;
	Ar << CoercedOriginalName;

	VersePathData.Serialize(Ar);
}

void UVerseFunction::AddReferencedObjects(UObject* InThis, FReferenceCollector& Collector)
{
	Super::AddReferencedObjects(InThis, Collector);
	UVerseFunction* This = static_cast<UVerseFunction*>(InThis);
	This->VersePathData.AddReferencedObjects(Collector);
#if WITH_VERSE_VM || defined(__INTELLISENSE__)
	Collector.AddReferencedVerseValue(This->Callee);
#endif
}

#if WITH_VERSE_VM || defined(__INTELLISENSE__)

namespace
{
DEFINE_FUNCTION(InvokeCalleeThunk)
{
	Verse::FOpResult OpResult{Verse::FOpResult::Error};

	UVerseFunction* ThisFunction = CastChecked<UVerseFunction>(Stack.CurrentNativeFunction);

	const bool bHasParams = ThisFunction->ParmsSize > 0;
	uint8* const Params = bHasParams ? static_cast<uint8*>(FMemory_Alloca_Aligned(ThisFunction->ParmsSize, ThisFunction->GetMinAlignment())) : nullptr;
	if (bHasParams)
	{
		ThisFunction->InitializeStruct(Params);
		for (TFieldIterator<FProperty> It(ThisFunction); It && It->HasAnyPropertyFlags(CPF_Parm); ++It)
		{
			Stack.StepCompiledIn(It->ContainerPtrToValuePtr<void>(Params), It->GetClass());
		}
	}
	P_FINISH;

	AutoRTFM::Open([&] {
		Verse::FRunningContext RunningContext = Verse::FRunningContextPromise{};
		Verse::VValue Self(Context);

		// Invoke the callee
		RunningContext.EnterVM([RunningContext, ThisFunction, Self, Params, &OpResult] {
			Verse::VFunction::Args ArgValues;
			for (TFieldIterator<FProperty> It(ThisFunction); It && It->HasAnyPropertyFlags(CPF_Parm); ++It)
			{
				const Verse::FOpResult ArgResult = Verse::VNativeRef::Get(RunningContext, Params, *It);
				if (!ArgResult.IsReturn())
				{
					OpResult = ArgResult;
					return;
				}
				ArgValues.Add(ArgResult.Value);
			}
			OpResult = ThisFunction->Callee->InvokeWithSelf(RunningContext, Self, ArgValues);
		});
	});

	if (bHasParams)
	{
		ThisFunction->DestroyStruct(Params);
	}

	// TODO: Marshal return value and handle other outcomes
	ensure(OpResult.IsReturn());
}
} // namespace
#endif

void UVerseFunction::Bind()
{
#if WITH_VERSE_VM || defined(__INTELLISENSE__)
	SetNativeFunc(&InvokeCalleeThunk);
#endif
#if WITH_VERSE_BPVM
	if (EnumHasAnyFlags(FunctionFlags, FUNC_Native) && EnumHasAnyFlags(VerseFunctionFlags, EVerseFunctionFlags::UHTTaskUpdate))
	{
		UClass* OwnerClass = GetOwnerClass();
		if (OwnerClass != nullptr)
		{
			FName Name = GetFName();
			FNativeFunctionLookup* Found = OwnerClass->NativeFunctionLookupTable.FindByPredicate([=](const FNativeFunctionLookup& NativeFunctionLookup) { return Name == NativeFunctionLookup.Name; });
			if (Found)
			{
				SetNativeFunc(Found->Pointer);
				return;
			}
		}

		if (TryBindingCoroutine())
		{
			return;
		}
	}

	UFunction::Bind();
#endif
}

#if WITH_VERSE_BPVM
bool UVerseFunction::TryBindingCoroutine()
{
	UClass* TaskClass = GetOwnerClass();
	if (TaskClass == nullptr)
	{
		return false;
	}

	FNameBuilder TaskClassName(TaskClass->GetFName());
	TStringView TaskClassNameView(TaskClassName.ToView());
	if (!TaskClassNameView.StartsWith(Verse::FPackageName::TaskUClassPrefix))
	{
		return false;
	}

	TaskClassNameView.RightChopInline(FCString::Strlen(Verse::FPackageName::TaskUClassPrefix));
	int Index;
	if (!TaskClassNameView.FindChar('$', Index))
	{
		return false;
	}

	FStringView ClassNameView = TaskClassNameView.Left(Index);
	FStringView FuncNameView = TaskClassNameView.RightChop(Index + 1);
	UClass* VerseClass = FindObjectFast<UClass>(TaskClass->GetOuter(), FName(ClassNameView));
	if (VerseClass == nullptr)
	{
		return false;
	}

	FName Name(FuncNameView);
	FNativeFunctionLookup* Found = VerseClass->NativeFunctionLookupTable.FindByPredicate([=](const FNativeFunctionLookup& NativeFunctionLookup) { return Name == NativeFunctionLookup.Name; });
	if (Found)
	{
		SetNativeFunc(Found->Pointer);
		TaskClass->NativeFunctionLookupTable.Emplace(GetFName(), Found->Pointer);
		return true;
	}
	return false;
}

#endif

#if WITH_VERSE_VM
FName UVerseFunction::GetUFunctionFName(Verse::VFunction& Callee)
{
	if (!Callee.HasProcedure())
	{
		return NAME_None;
	}

	FUtf8StringView Name;
	if (Verse::VProcedure* Procedure = Callee.Procedure.Get().DynamicCast<Verse::VProcedure>())
	{
		Name = Procedure->Name->AsStringView();
	}
	else if (Verse::VNativeProcedure* NativeProcedure = Callee.Procedure.Get().DynamicCast<Verse::VNativeProcedure>())
	{
		Name = NativeProcedure->Name->AsStringView();
	}
	else
	{
		VERSE_UNREACHABLE();
	}
	return Verse::Names::VerseFuncToUEFName(StringCast<TCHAR>(Name.GetData(), Name.Len()));
}
#endif
