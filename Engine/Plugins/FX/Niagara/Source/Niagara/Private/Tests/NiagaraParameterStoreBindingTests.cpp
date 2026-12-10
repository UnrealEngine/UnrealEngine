// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Misc/AutomationTest.h"

#if WITH_DEV_AUTOMATION_TESTS && WITH_EDITOR

#include "NiagaraDataInterfaceCurve.h"
#include "NiagaraParameterStore.h"
#include "NiagaraTypes.h"
#include "UObject/Package.h"
#include "UObject/StrongObjectPtr.h"
#include "UObject/UObjectGlobals.h"

namespace UE::Niagara::ParameterStoreBindingTests
{
	static FNiagaraVariable SharedFloat() { return FNiagaraVariable(FNiagaraTypeDefinition::GetFloatDef(), TEXT("Bind.SharedFloat")); }
	static FNiagaraVariable SharedVec3() { return FNiagaraVariable(FNiagaraTypeDefinition::GetVec3Def(), TEXT("Bind.SharedVec3")); }
	static FNiagaraVariable SourceOnlyInt() { return FNiagaraVariable(FNiagaraTypeDefinition::GetIntDef(), TEXT("Bind.SourceOnlyInt")); }
	static FNiagaraVariable DestOnlyVec4() { return FNiagaraVariable(FNiagaraTypeDefinition::GetVec4Def(), TEXT("Bind.DestOnlyVec4")); }
	static FNiagaraVariable LateFloat() { return FNiagaraVariable(FNiagaraTypeDefinition::GetFloatDef(), TEXT("Bind.LateFloat")); }
	static FNiagaraVariable SharedObject() { return FNiagaraVariable(FNiagaraTypeDefinition::GetUObjectDef(), TEXT("Bind.SharedObject")); }

	static FNiagaraVariable MakeCurveVar()
	{
		return FNiagaraVariable(FNiagaraTypeDefinition(UNiagaraDataInterfaceCurve::StaticClass()), TEXT("Bind.SharedCurve"));
	}

	static const FVector3f SourceVec3(3.0f, -4.0f, 5.5f);
	static const FVector4f DestOnlyValue(9.0f, 8.0f, 7.0f, 6.0f);

	/**
	 * A source and a destination that share a float and a vec3. The destination holds an extra value first, so the shared
	 * parameters sit at different offsets in the two stores and a binding that confused source and destination offsets would show.
	 */
	struct FBoundPair
	{
		FNiagaraParameterStore Source;
		FNiagaraParameterStore Dest;

		FBoundPair()
		{
			Source.DebugName = TEXT("BindingTestSource");
			Dest.DebugName = TEXT("BindingTestDest");

			Source.SetParameterValue(SourceSentinelInt, SourceOnlyInt(), true);
			Source.SetParameterValue(1.25f, SharedFloat(), true);
			Source.SetParameterValue(SourceVec3, SharedVec3(), true);

			Dest.SetParameterValue(DestOnlyValue, DestOnlyVec4(), true);
			Dest.SetParameterValue(-100.0f, SharedFloat(), true);
			Dest.SetParameterValue(FVector3f(-100.0f), SharedVec3(), true);
		}

		~FBoundPair()
		{
			Source.UnbindAll();
			Dest.UnbindAll();
		}

		static constexpr int32 SourceSentinelInt = 31337;
	};
}

BEGIN_DEFINE_SPEC(FNiagaraParameterStoreBindingSpec, "Niagara.Runtime.ParameterStore.Bindings",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
END_DEFINE_SPEC(FNiagaraParameterStoreBindingSpec)

void FNiagaraParameterStoreBindingSpec::Define()
{
	using namespace UE::Niagara::ParameterStoreBindingTests;

	Describe(TEXT("Bind"), [this]()
	{
		It(TEXT("primes the destination with the shared source values"), [this]()
		{
			FBoundPair Pair;
			Pair.Source.Bind(&Pair.Dest);

			TestEqual(TEXT("Shared float was copied on bind"), Pair.Dest.GetParameterValue<float>(SharedFloat()), 1.25f);
			TestEqual(TEXT("Shared vec3 was copied on bind"), Pair.Dest.GetParameterValue<FVector3f>(SharedVec3()), SourceVec3);
			TestTrue(TEXT("The destination lists the source"), Pair.Dest.GetSourceParameterStores().Contains(&Pair.Source));
		});

		It(TEXT("touches only parameters both stores hold"), [this]()
		{
			FBoundPair Pair;
			Pair.Source.Bind(&Pair.Dest);
			Pair.Source.SetParameterValue(2.5f, SharedFloat());
			Pair.Source.Tick();

			TestEqual(TEXT("Destination-only value is untouched"), Pair.Dest.GetParameterValue<FVector4f>(DestOnlyVec4()), DestOnlyValue);
			TestEqual(TEXT("Source-only parameter is not added to the destination"), Pair.Dest.IndexOf(SourceOnlyInt()), (int32)INDEX_NONE);
			TestEqual(TEXT("Destination keeps its own parameter count"), Pair.Dest.Num(), 3);
		});

		It(TEXT("verifies as consistent"), [this]()
		{
			FBoundPair Pair;
			Pair.Source.Bind(&Pair.Dest);
			TestTrue(TEXT("A fresh binding verifies"), Pair.Source.VerifyBinding(&Pair.Dest));
		});
	});

	Describe(TEXT("Tick"), [this]()
	{
		It(TEXT("pushes changed source values to the destination"), [this]()
		{
			FBoundPair Pair;
			Pair.Source.Bind(&Pair.Dest);
			Pair.Source.Tick();

			Pair.Source.SetParameterValue(2.5f, SharedFloat());
			Pair.Source.SetParameterValue(FVector3f(0.5f, 0.25f, 0.125f), SharedVec3());
			TestEqual(TEXT("The destination does not change before the tick"), Pair.Dest.GetParameterValue<float>(SharedFloat()), 1.25f);
			Pair.Source.Tick();

			TestEqual(TEXT("Changed float reached the destination"), Pair.Dest.GetParameterValue<float>(SharedFloat()), 2.5f);
			TestEqual(TEXT("Changed vec3 reached the destination"), Pair.Dest.GetParameterValue<FVector3f>(SharedVec3()), FVector3f(0.5f, 0.25f, 0.125f));
		});

		It(TEXT("does not push when the source is clean"), [this]()
		{
			FBoundPair Pair;
			Pair.Source.Bind(&Pair.Dest);
			Pair.Source.Tick();
			TestFalse(TEXT("A tick leaves the source clean"), Pair.Source.GetParametersDirty());

			// A value written straight into the destination must survive a tick of a source that has not changed.
			Pair.Dest.SetParameterValue(77.0f, SharedFloat());
			Pair.Source.Tick();
			TestEqual(TEXT("A clean source does not overwrite the destination"), Pair.Dest.GetParameterValue<float>(SharedFloat()), 77.0f);
		});

		It(TEXT("pushes data interfaces and objects"), [this]()
		{
			TStrongObjectPtr<UNiagaraDataInterfaceCurve> CurveA(NewObject<UNiagaraDataInterfaceCurve>(GetTransientPackage(), NAME_None, RF_Transient));
			TStrongObjectPtr<UNiagaraDataInterfaceCurve> CurveB(NewObject<UNiagaraDataInterfaceCurve>(GetTransientPackage(), NAME_None, RF_Transient));
			TStrongObjectPtr<UObject> ObjectA(NewObject<UNiagaraDataInterfaceCurve>(GetTransientPackage(), NAME_None, RF_Transient));
			TStrongObjectPtr<UObject> ObjectB(NewObject<UNiagaraDataInterfaceCurve>(GetTransientPackage(), NAME_None, RF_Transient));
			const FNiagaraVariable CurveVar = MakeCurveVar();

			FBoundPair Pair;
			Pair.Source.AddParameter(CurveVar, false);
			Pair.Source.AddParameter(SharedObject(), false);
			Pair.Source.SetDataInterface(CurveA.Get(), CurveVar);
			Pair.Source.SetUObject(ObjectA.Get(), SharedObject());
			Pair.Dest.AddParameter(SharedObject(), false);
			Pair.Dest.AddParameter(CurveVar, false);
			Pair.Source.Bind(&Pair.Dest);
			TestTrue(TEXT("Bind copied the data interface"), Pair.Dest.GetDataInterface(CurveVar) == CurveA.Get());
			TestTrue(TEXT("Bind copied the object"), Pair.Dest.GetUObject(SharedObject()) == ObjectA.Get());
			Pair.Source.Tick();

			Pair.Source.SetDataInterface(CurveB.Get(), CurveVar);
			Pair.Source.SetUObject(ObjectB.Get(), SharedObject());
			Pair.Source.Tick();
			TestTrue(TEXT("Changed data interface reached the destination"), Pair.Dest.GetDataInterface(CurveVar) == CurveB.Get());
			TestTrue(TEXT("Changed object reached the destination"), Pair.Dest.GetUObject(SharedObject()) == ObjectB.Get());
		});

		It(TEXT("feeds every bound destination"), [this]()
		{
			FBoundPair Pair;
			FNiagaraParameterStore SecondDest;
			SecondDest.AddParameter(SharedFloat());
			Pair.Source.Bind(&Pair.Dest);
			Pair.Source.Bind(&SecondDest);
			Pair.Source.Tick();

			Pair.Source.SetParameterValue(6.0f, SharedFloat());
			Pair.Source.Tick();
			TestEqual(TEXT("First destination updated"), Pair.Dest.GetParameterValue<float>(SharedFloat()), 6.0f);
			TestEqual(TEXT("Second destination updated"), SecondDest.GetParameterValue<float>(SharedFloat()), 6.0f);
			Pair.Source.Unbind(&SecondDest);
		});
	});

	Describe(TEXT("Unbind"), [this]()
	{
		It(TEXT("stops propagation to that destination only"), [this]()
		{
			FBoundPair Pair;
			FNiagaraParameterStore SecondDest;
			SecondDest.AddParameter(SharedFloat());
			Pair.Source.Bind(&Pair.Dest);
			Pair.Source.Bind(&SecondDest);
			Pair.Source.Unbind(&Pair.Dest);

			Pair.Source.SetParameterValue(6.0f, SharedFloat());
			Pair.Source.Tick();
			TestEqual(TEXT("Unbound destination keeps its value"), Pair.Dest.GetParameterValue<float>(SharedFloat()), 1.25f);
			TestFalse(TEXT("Unbound destination no longer lists the source"), Pair.Dest.GetSourceParameterStores().Contains(&Pair.Source));
			TestEqual(TEXT("The other destination still updates"), SecondDest.GetParameterValue<float>(SharedFloat()), 6.0f);
			Pair.Source.Unbind(&SecondDest);
		});

		It(TEXT("all stops propagation to every destination"), [this]()
		{
			FBoundPair Pair;
			FNiagaraParameterStore SecondDest;
			SecondDest.AddParameter(SharedFloat());
			Pair.Source.Bind(&Pair.Dest);
			Pair.Source.Bind(&SecondDest);
			Pair.Source.UnbindAll();

			Pair.Source.SetParameterValue(6.0f, SharedFloat());
			Pair.Source.Tick();
			TestEqual(TEXT("First destination keeps its value"), Pair.Dest.GetParameterValue<float>(SharedFloat()), 1.25f);
			TestEqual(TEXT("Second destination keeps its value"), SecondDest.GetParameterValue<float>(SharedFloat()), 1.25f);
			TestEqual(TEXT("No destination lists the source"), Pair.Dest.GetSourceParameterStores().Num() + SecondDest.GetSourceParameterStores().Num(), 0);
		});

		It(TEXT("from source stores detaches the destination"), [this]()
		{
			FBoundPair Pair;
			Pair.Source.Bind(&Pair.Dest);
			Pair.Dest.UnbindFromSourceStores();

			Pair.Source.SetParameterValue(6.0f, SharedFloat());
			Pair.Source.Tick();
			TestEqual(TEXT("Detached destination keeps its value"), Pair.Dest.GetParameterValue<float>(SharedFloat()), 1.25f);
			TestEqual(TEXT("Detached destination has no sources"), Pair.Dest.GetSourceParameterStores().Num(), 0);
		});
	});

	Describe(TEXT("Rebind"), [this]()
	{
		It(TEXT("follows a source layout change that moves the shared offsets"), [this]()
		{
			FBoundPair Pair;
			Pair.Source.Bind(&Pair.Dest);
			Pair.Source.Tick();

			// Removing the source-only value repacks the source, so the bound source offsets go stale unless the store rebinds.
			Pair.Source.RemoveParameter(SourceOnlyInt());
			Pair.Source.SetParameterValue(8.0f, SharedFloat());
			Pair.Source.Tick();
			TestEqual(TEXT("Float still reaches the destination after the repack"), Pair.Dest.GetParameterValue<float>(SharedFloat()), 8.0f);
			TestEqual(TEXT("Vec3 still reads the right source bytes"), Pair.Dest.GetParameterValue<FVector3f>(SharedVec3()), SourceVec3);
			TestTrue(TEXT("The binding verifies after the layout change"), Pair.Source.VerifyBinding(&Pair.Dest));
		});

		It(TEXT("binds a parameter added to both stores after an explicit rebind"), [this]()
		{
			FBoundPair Pair;
			Pair.Source.Bind(&Pair.Dest);
			Pair.Source.Tick();

			Pair.Dest.AddParameter(LateFloat());
			Pair.Source.AddParameter(LateFloat(), true, false);
			Pair.Source.SetParameterValue(4.0f, LateFloat());

			AddExpectedError(TEXT("Parameters missing from binding"), EAutomationExpectedErrorFlags::Contains, 1);
			AddExpectedError(TEXT("Bind.LateFloat()"), EAutomationExpectedErrorFlags::Contains, 1);
			TestFalse(TEXT("Before the rebind the binding reports the missing parameter"), Pair.Source.VerifyBinding(&Pair.Dest));

			Pair.Source.Rebind();
			TestTrue(TEXT("After the rebind the binding verifies"), Pair.Source.VerifyBinding(&Pair.Dest));
			TestEqual(TEXT("Rebind primed the new parameter"), Pair.Dest.GetParameterValue<float>(LateFloat()), 4.0f);

			Pair.Source.SetParameterValue(5.0f, LateFloat());
			Pair.Source.Tick();
			TestEqual(TEXT("The new parameter propagates on tick"), Pair.Dest.GetParameterValue<float>(LateFloat()), 5.0f);
		});
	});

	Describe(TEXT("TransferBindings"), [this]()
	{
		It(TEXT("moves every destination to the other store"), [this]()
		{
			FBoundPair Pair;
			FNiagaraParameterStore NewSource;
			NewSource.SetParameterValue(10.0f, SharedFloat(), true);
			Pair.Source.Bind(&Pair.Dest);
			Pair.Source.TransferBindings(NewSource);

			TestEqual(TEXT("The new source primed the destination"), Pair.Dest.GetParameterValue<float>(SharedFloat()), 10.0f);
			TestTrue(TEXT("The destination lists the new source"), Pair.Dest.GetSourceParameterStores().Contains(&NewSource));
			TestFalse(TEXT("The destination no longer lists the old source"), Pair.Dest.GetSourceParameterStores().Contains(&Pair.Source));

			Pair.Source.SetParameterValue(20.0f, SharedFloat());
			Pair.Source.Tick();
			TestEqual(TEXT("The old source no longer drives the destination"), Pair.Dest.GetParameterValue<float>(SharedFloat()), 10.0f);

			NewSource.SetParameterValue(30.0f, SharedFloat());
			NewSource.Tick();
			TestEqual(TEXT("The new source drives the destination"), Pair.Dest.GetParameterValue<float>(SharedFloat()), 30.0f);
			NewSource.UnbindAll();
		});
	});
}

#endif // WITH_DEV_AUTOMATION_TESTS && WITH_EDITOR
