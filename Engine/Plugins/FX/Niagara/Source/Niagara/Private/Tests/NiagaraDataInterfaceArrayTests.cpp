// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Misc/AutomationTest.h"

#if WITH_DEV_AUTOMATION_TESTS && WITH_EDITOR

#include "NiagaraComponent.h"
#include "NiagaraDataInterfaceArrayFloat.h"
#include "NiagaraDataInterfaceArrayFunctionLibrary.h"
#include "NiagaraDataInterfaceArrayImpl.h"
#include "NiagaraDataInterfaceArrayInt.h"
#include "NiagaraSystem.h"
#include "NiagaraTestVMFunctionContext.h"
#include "NiagaraTypes.h"
#include "UObject/Package.h"
#include "UObject/StrongObjectPtr.h"

namespace NiagaraDataInterfaceArrayTestsLocal
{
	using UE::Niagara::Test::FTestVMFunctionContext;

	const FName FloatParameterName(TEXT("TestFloatArray"));
	const FName IntParameterName(TEXT("TestIntArray"));

	/** A transient system exposing one float array and one int32 array user parameter, each with a non-empty default. */
	UNiagaraSystem* CreateSystemWithArrayParameters(const TArray<float>& FloatDefault, const TArray<int32>& IntDefault)
	{
		UNiagaraSystem* System = NewObject<UNiagaraSystem>(GetTransientPackage(), NAME_None, RF_Transient);
		System->ResetToEmptySystem();
		FNiagaraUserRedirectionParameterStore& Exposed = System->GetExposedParameters();

		const FNiagaraVariable FloatVar(FNiagaraTypeDefinition(UNiagaraDataInterfaceArrayFloat::StaticClass()), *(FString(TEXT("User.")) + FloatParameterName.ToString()));
		UNiagaraDataInterfaceArrayFloat* FloatDI = NewObject<UNiagaraDataInterfaceArrayFloat>(System, NAME_None, RF_Transient);
		FloatDI->FloatData = FloatDefault;
		Exposed.AddParameter(FloatVar, false);
		Exposed.SetDataInterface(FloatDI, FloatVar);

		const FNiagaraVariable IntVar(FNiagaraTypeDefinition(UNiagaraDataInterfaceArrayInt32::StaticClass()), *(FString(TEXT("User.")) + IntParameterName.ToString()));
		UNiagaraDataInterfaceArrayInt32* IntDI = NewObject<UNiagaraDataInterfaceArrayInt32>(System, NAME_None, RF_Transient);
		IntDI->IntData = IntDefault;
		Exposed.AddParameter(IntVar, false);
		Exposed.SetDataInterface(IntDI, IntVar);
		return System;
	}

	template<typename TDataInterface>
	TDataInterface* GetSystemDefault(UNiagaraSystem* System, FName Name)
	{
		const FNiagaraVariable Var(FNiagaraTypeDefinition(TDataInterface::StaticClass()), *(FString(TEXT("User.")) + Name.ToString()));
		return Cast<TDataInterface>(System->GetExposedParameters().GetDataInterface(Var));
	}

	/** Binds one of the array DI's VM functions by name, as the VM would when it links a script. */
	FVMExternalFunction BindFunction(UNiagaraDataInterface* DataInterface, FName FunctionName, int32 NumInputs, int32 NumOutputs, void* InstanceData)
	{
		FVMExternalFunctionBindingInfo BindingInfo;
		BindingInfo.Name = FunctionName;
		BindingInfo.InputParamLocations.Init(true, NumInputs);
		BindingInfo.NumOutputs = NumOutputs;
		FVMExternalFunction Function;
		DataInterface->GetVMExternalFunction(BindingInfo, InstanceData, Function);
		return Function;
	}

	/** Per-instance state as InitPerInstanceData leaves it: not yet modified, so reads see the data interface's array. */
	using FFloatInstanceData = FNDIArrayInstanceData_GameThread<float>;
}

/**
 * The array data interfaces' CPU contracts.
 *
 * FunctionLibrary: UNiagaraDataInterfaceArrayFunctionLibrary's Set and Get on a component that has an asset but has not
 * been activated write and read the component's own copy of the user parameter, so a Blueprint that fills an array
 * before activation sees its data, and the system's default stays untouched. Catches a set that does not reach the
 * override, a get that reads the asset's default, and an override that aliases the asset's data interface.
 *
 * VM: the float array's VM functions, called through the bound external function with a hand-built VM context. Length
 * and Get read the data interface's array until something writes; SetArrayElem, Add and RemoveLast write a per-instance
 * copy, honour their skip flags and bounds, and never modify the data interface's own array, which other instances of
 * the system share. Catches wrong lengths or elements, writes that ignore the skip flag or the bounds, pops from the
 * wrong end, and writes that leak into the shared asset data.
 *
 * Neither part simulates or renders, so the spec runs without an RHI.
 */
BEGIN_DEFINE_SPEC(FNiagaraDataInterfaceArraySpec, "Niagara.Runtime.DataInterfaces.Array",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
	TStrongObjectPtr<UNiagaraSystem> System;
	TStrongObjectPtr<UNiagaraComponent> Component;
	TStrongObjectPtr<UNiagaraDataInterfaceArrayFloat> FloatDI;
END_DEFINE_SPEC(FNiagaraDataInterfaceArraySpec)

void FNiagaraDataInterfaceArraySpec::Define()
{
	using namespace NiagaraDataInterfaceArrayTestsLocal;

	Describe(TEXT("FunctionLibrary"), [this]()
	{
		BeforeEach([this]()
		{
			System.Reset(CreateSystemWithArrayParameters({ 9.0f }, { 9 }));
			Component.Reset(NewObject<UNiagaraComponent>(GetTransientPackage(), NAME_None, RF_Transient));
			Component->SetAsset(System.Get());
		});

		AfterEach([this]()
		{
			Component->MarkAsGarbage();
			Component.Reset();
			System->MarkAsGarbage();
			System.Reset();
		});

		It(TEXT("SetNiagaraArrayFloat then GetNiagaraArrayFloat round-trips through the component's override and leaves the system default unchanged"), [this]()
		{
			const TArray<float> Expected = { 1.5f, -2.25f, 0.0f, 1000.0f };
			TestEqual(TEXT("Fixture: before any set, Get reads the system default"), UNiagaraDataInterfaceArrayFunctionLibrary::GetNiagaraArrayFloat(Component.Get(), FloatParameterName), TArray<float>({ 9.0f }));

			UNiagaraDataInterfaceArrayFunctionLibrary::SetNiagaraArrayFloat(Component.Get(), FloatParameterName, Expected);

			TestEqual(TEXT("Get returns exactly the array Set wrote"), UNiagaraDataInterfaceArrayFunctionLibrary::GetNiagaraArrayFloat(Component.Get(), FloatParameterName), Expected);
			UNiagaraDataInterfaceArrayFloat* Default = GetSystemDefault<UNiagaraDataInterfaceArrayFloat>(System.Get(), FloatParameterName);
			if (TestNotNull(TEXT("Fixture: the system still exposes its float array default"), Default))
			{
				TestEqual(TEXT("Setting the component's array does not modify the system's default"), Default->FloatData, TArray<float>({ 9.0f }));
			}
		});

		It(TEXT("SetNiagaraArrayInt32 then GetNiagaraArrayInt32 round-trips through the component's override and leaves the system default unchanged"), [this]()
		{
			const TArray<int32> Expected = { -7, 0, 42, TNumericLimits<int32>::Max() };
			TestEqual(TEXT("Fixture: before any set, Get reads the system default"), UNiagaraDataInterfaceArrayFunctionLibrary::GetNiagaraArrayInt32(Component.Get(), IntParameterName), TArray<int32>({ 9 }));

			UNiagaraDataInterfaceArrayFunctionLibrary::SetNiagaraArrayInt32(Component.Get(), IntParameterName, Expected);

			TestEqual(TEXT("Get returns exactly the array Set wrote"), UNiagaraDataInterfaceArrayFunctionLibrary::GetNiagaraArrayInt32(Component.Get(), IntParameterName), Expected);
			UNiagaraDataInterfaceArrayInt32* Default = GetSystemDefault<UNiagaraDataInterfaceArrayInt32>(System.Get(), IntParameterName);
			if (TestNotNull(TEXT("Fixture: the system still exposes its int32 array default"), Default))
			{
				TestEqual(TEXT("Setting the component's array does not modify the system's default"), Default->IntData, TArray<int32>({ 9 }));
			}
		});
	});

	Describe(TEXT("VM"), [this]()
	{
		BeforeEach([this]()
		{
			FloatDI.Reset(NewObject<UNiagaraDataInterfaceArrayFloat>(GetTransientPackage(), NAME_None, RF_Transient));
			FloatDI->FloatData = { 1.5f, -2.0f, 4.0f };
		});

		AfterEach([this]()
		{
			FloatDI->MarkAsGarbage();
			FloatDI.Reset();
		});

		It(TEXT("Length reports the array's element count to every instance"), [this]()
		{
			FFloatInstanceData InstanceData;
			FTestVMFunctionContext Context(4);
			Context.AddUserPtr(&InstanceData);
			const int32 OutLength = Context.AddOutput();

			const bool bRan = Context.Execute(BindFunction(FloatDI.Get(), FNiagaraDataInterfaceArrayImplInternal::Function_LengthName, 1, 1, &InstanceData));
			if (!TestTrue(TEXT("Fixture: Length binds and reads exactly the DI and one output register"), bRan))
			{
				return;
			}
			for (int32 Instance = 0; Instance < Context.GetNumInstances(); ++Instance)
			{
				TestEqual(*FString::Printf(TEXT("Length for instance %d is the number of elements"), Instance), Context.GetOutput<int32>(OutLength, Instance), 3);
			}
		});

		It(TEXT("Get returns the element at each instance's own index"), [this]()
		{
			FFloatInstanceData InstanceData;
			FTestVMFunctionContext Context(4);
			Context.AddUserPtr(&InstanceData);
			Context.AddInput<int32>(TArray<int32>({ 2, 0, 1, 2 }));
			const int32 OutValue = Context.AddOutput();

			const bool bRan = Context.Execute(BindFunction(FloatDI.Get(), FNiagaraDataInterfaceArrayImplInternal::Function_GetName, 2, 1, &InstanceData));
			if (!TestTrue(TEXT("Fixture: Get binds and reads exactly the DI, the index and one output register"), bRan))
			{
				return;
			}
			const float Expected[] = { 4.0f, 1.5f, -2.0f, 4.0f };
			for (int32 Instance = 0; Instance < Context.GetNumInstances(); ++Instance)
			{
				TestEqual(*FString::Printf(TEXT("Get for instance %d returns the element at its index"), Instance), Context.GetOutput<float>(OutValue, Instance), Expected[Instance]);
			}
		});

		It(TEXT("SetArrayElem writes in-range, unskipped elements into the instance's copy and leaves the data interface's array unchanged"), [this]()
		{
			FFloatInstanceData InstanceData;
			FTestVMFunctionContext Context(3);
			Context.AddUserPtr(&InstanceData);
			Context.AddInput<FNiagaraBool>(TArray<FNiagaraBool>({ FNiagaraBool(false), FNiagaraBool(true), FNiagaraBool(false) }));
			Context.AddInput<int32>(TArray<int32>({ 1, 0, 7 }));
			Context.AddInput<float>(TArray<float>({ 10.0f, 99.0f, 5.0f }));

			const bool bRan = Context.Execute(BindFunction(FloatDI.Get(), FNiagaraDataInterfaceArrayImplInternal::Function_SetArrayElemName, 4, 0, &InstanceData));
			if (!TestTrue(TEXT("Fixture: SetArrayElem binds and reads exactly the DI, skip flag, index and value"), bRan))
			{
				return;
			}
			TestTrue(TEXT("A write marks the instance's copy as modified"), InstanceData.bIsModified);
			TestEqual(TEXT("Only the unskipped, in-range write lands; the skipped one and the out-of-range one change nothing"), InstanceData.ArrayData, TArray<float>({ 1.5f, 10.0f, 4.0f }));
			TestEqual(TEXT("The data interface's own array, shared by every instance, is unchanged"), FloatDI->FloatData, TArray<float>({ 1.5f, -2.0f, 4.0f }));
		});

		It(TEXT("Add appends each unskipped value in instance order to the instance's copy"), [this]()
		{
			FFloatInstanceData InstanceData;
			FTestVMFunctionContext Context(3);
			Context.AddUserPtr(&InstanceData);
			Context.AddInput<FNiagaraBool>(TArray<FNiagaraBool>({ FNiagaraBool(false), FNiagaraBool(true), FNiagaraBool(false) }));
			Context.AddInput<float>(TArray<float>({ 7.0f, 99.0f, 8.0f }));

			const bool bRan = Context.Execute(BindFunction(FloatDI.Get(), FNiagaraDataInterfaceArrayImplInternal::Function_AddName, 3, 0, &InstanceData));
			if (!TestTrue(TEXT("Fixture: Add binds and reads exactly the DI, skip flag and value"), bRan))
			{
				return;
			}
			TestEqual(TEXT("Unskipped values are appended after the existing elements, in instance order"), InstanceData.ArrayData, TArray<float>({ 1.5f, -2.0f, 4.0f, 7.0f, 8.0f }));
			TestEqual(TEXT("The data interface's own array is unchanged"), FloatDI->FloatData, TArray<float>({ 1.5f, -2.0f, 4.0f }));

			FTestVMFunctionContext LengthContext(1);
			LengthContext.AddUserPtr(&InstanceData);
			const int32 OutLength = LengthContext.AddOutput();
			if (TestTrue(TEXT("Fixture: Length runs after Add"), LengthContext.Execute(BindFunction(FloatDI.Get(), FNiagaraDataInterfaceArrayImplInternal::Function_LengthName, 1, 1, &InstanceData))))
			{
				TestEqual(TEXT("Length after Add reads the instance's grown copy"), LengthContext.GetOutput<int32>(OutLength, 0), 5);
			}
		});

		It(TEXT("RemoveLast pops from the end with a valid flag, and reports invalid with the default once the array is empty"), [this]()
		{
			FloatDI->FloatData = { 1.5f, -2.0f };
			FFloatInstanceData InstanceData;
			FTestVMFunctionContext Context(4);
			Context.AddUserPtr(&InstanceData);
			Context.AddInput<FNiagaraBool>(TArray<FNiagaraBool>({ FNiagaraBool(false), FNiagaraBool(true), FNiagaraBool(false), FNiagaraBool(false) }));
			const int32 OutValue = Context.AddOutput();
			const int32 OutValid = Context.AddOutput();

			const bool bRan = Context.Execute(BindFunction(FloatDI.Get(), FNiagaraDataInterfaceArrayImplInternal::Function_RemoveLastElemName, 2, 2, &InstanceData));
			if (!TestTrue(TEXT("Fixture: RemoveLast binds and reads exactly the DI, skip flag, value and valid outputs"), bRan))
			{
				return;
			}
			TestEqual(TEXT("Instance 0 pops the last element"), Context.GetOutput<float>(OutValue, 0), -2.0f);
			TestTrue(TEXT("Instance 0 reports its pop as valid"), Context.GetOutput<FNiagaraBool>(OutValid, 0).GetValue());
			TestFalse(TEXT("Instance 1 is skipped and reports invalid"), Context.GetOutput<FNiagaraBool>(OutValid, 1).GetValue());
			TestEqual(TEXT("Instance 2 pops the element that is now last"), Context.GetOutput<float>(OutValue, 2), 1.5f);
			TestTrue(TEXT("Instance 2 reports its pop as valid"), Context.GetOutput<FNiagaraBool>(OutValid, 2).GetValue());
			TestEqual(TEXT("Instance 3 finds the array empty and gets the default value"), Context.GetOutput<float>(OutValue, 3), 0.0f);
			TestFalse(TEXT("Instance 3 reports its pop on an empty array as invalid"), Context.GetOutput<FNiagaraBool>(OutValid, 3).GetValue());
			TestEqual(TEXT("The instance's copy is empty after two pops"), InstanceData.ArrayData.Num(), 0);
			TestEqual(TEXT("The data interface's own array is unchanged"), FloatDI->FloatData, TArray<float>({ 1.5f, -2.0f }));
		});
	});
}

#endif // WITH_DEV_AUTOMATION_TESTS && WITH_EDITOR
