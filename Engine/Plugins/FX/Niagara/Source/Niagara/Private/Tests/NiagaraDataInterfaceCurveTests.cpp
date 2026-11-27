// Copyright Epic Games, Inc. All Rights Reserved.

#include "Misc/AutomationTest.h"

#if WITH_DEV_AUTOMATION_TESTS && WITH_EDITOR

#include "NiagaraDataInterfaceCurve.h"
#include "NiagaraTestVMFunctionContext.h"
#include "UObject/Package.h"
#include "UObject/PropertyAccessUtil.h"
#include "UObject/StrongObjectPtr.h"

namespace NiagaraDataInterfaceCurveTestsLocal
{
	using UE::Niagara::Test::FTestVMFunctionContext;

	/** A linear curve from 1 at time 0 to 3 at time 1, so it reads 2 at time 0.5. */
	FRichCurve MakeLinearCurve()
	{
		FRichCurve Curve;
		Curve.SetKeyInterpMode(Curve.AddKey(0.0f, 1.0f), RCIM_Linear);
		Curve.SetKeyInterpMode(Curve.AddKey(1.0f, 3.0f), RCIM_Linear);
		return Curve;
	}

	/** Samples the curve at X through its bound VM function, as a compiled script would. */
	float SampleWithVM(UNiagaraDataInterfaceCurve& DataInterface, float X)
	{
		FVMExternalFunctionBindingInfo BindingInfo;
		BindingInfo.Name = DataInterface.GetCurveSampleFunctionName();
		BindingInfo.InputParamLocations.Init(true, 1);
		BindingInfo.NumOutputs = 1;
		FVMExternalFunction Function;
		DataInterface.GetVMExternalFunction(BindingInfo, nullptr, Function);

		FTestVMFunctionContext Context(1);
		Context.AddConstantInput<float>(X);
		const int32 Output = Context.AddOutput();
		return Context.Execute(Function) ? Context.GetOutput<float>(Output, 0) : -1.0f;
	}
}

/**
 * Curve data interfaces sample a lookup table built from their keys, so every edit to the keys or the table settings must rebuild it.
 * Catches a curve whose keys read back correctly while the simulation samples a stale table, as when Python or a toolset writes the curve.
 */
BEGIN_DEFINE_SPEC(FNiagaraDataInterfaceCurveSpec, "Niagara.Runtime.DataInterfaces.Curve",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
	TStrongObjectPtr<UNiagaraDataInterfaceCurve> DataInterface;
END_DEFINE_SPEC(FNiagaraDataInterfaceCurveSpec)

void FNiagaraDataInterfaceCurveSpec::Define()
{
	using namespace NiagaraDataInterfaceCurveTestsLocal;

	BeforeEach([this]()
	{
		DataInterface.Reset(NewObject<UNiagaraDataInterfaceCurve>(GetTransientPackage(), NAME_None, RF_Transient));
		// Keep the full table so fx.Niagara.LUT.OptimizeThreshold can't change the sampled values.
		DataInterface->bOptimizeLUT = false;
	});

	AfterEach([this]()
	{
		DataInterface->MarkAsGarbage();
		DataInterface.Reset();
	});

	It(TEXT("Samples a curve written through the property path Python's set_editor_property uses"), [this]()
	{
		const FRichCurve NewCurve = MakeLinearCurve();
		const FProperty* CurveProperty = FindFProperty<FProperty>(UNiagaraDataInterfaceCurve::StaticClass(), GET_MEMBER_NAME_CHECKED(UNiagaraDataInterfaceCurve, Curve));
		const EPropertyAccessResultFlags Result = PropertyAccessUtil::SetPropertyValue_Object(CurveProperty, DataInterface.Get(), CurveProperty, &NewCurve, INDEX_NONE, PropertyAccessUtil::EditorReadOnlyFlags, EPropertyAccessChangeNotifyMode::Default);

		TestEqual(TEXT("Fixture: the write succeeds"), Result, EPropertyAccessResultFlags::Success);
		TestEqual(TEXT("Fixture: the keys read back"), DataInterface->Curve.Eval(0.5f), 2.0f, 0.001f);
		TestTrue(TEXT("Fixture: the VM samples the lookup table"), static_cast<bool>(DataInterface->bUseLUT));
		TestEqual(TEXT("The VM samples the written curve"), SampleWithVM(*DataInterface, 0.5f), 2.0f, 0.01f);
	});

	It(TEXT("Samples the curve after the lookup table is turned on through the property path"), [this]()
	{
		DataInterface->bUseLUT = false;
		DataInterface->Curve = MakeLinearCurve();
		TestEqual(TEXT("Fixture: without the lookup table the VM evaluates the keys"), SampleWithVM(*DataInterface, 0.5f), 2.0f, 0.01f);

		FProperty* UseLUTProperty = FindFProperty<FProperty>(UNiagaraDataInterfaceCurveBase::StaticClass(), TEXT("bUseLUT"));
		DataInterface->PreEditChange(UseLUTProperty);
		DataInterface->bUseLUT = true;
		FPropertyChangedEvent Event(UseLUTProperty, EPropertyChangeType::ValueSet);
		DataInterface->PostEditChangeProperty(Event);

		TestEqual(TEXT("The VM samples the curve through the lookup table"), SampleWithVM(*DataInterface, 0.5f), 2.0f, 0.01f);
	});
}

#endif
