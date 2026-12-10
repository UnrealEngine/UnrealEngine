// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Misc/AutomationTest.h"

#if WITH_DEV_AUTOMATION_TESTS && WITH_EDITOR

#include "Math/Matrix.h"
#include "NiagaraDataInterfaceCurve.h"
#include "NiagaraParameterStore.h"
#include "NiagaraTypes.h"
#include "UObject/Package.h"
#include "UObject/StrongObjectPtr.h"
#include "UObject/UObjectGlobals.h"

namespace UE::Niagara::ParameterStoreCoreTests
{
	// The VM reads parameter data in whole vector registers, so the buffer must hold the data rounded up to a register plus one spare register.
	static constexpr int32 VMRegisterBytes = 16;

	static FNiagaraVariable FloatVar() { return FNiagaraVariable(FNiagaraTypeDefinition::GetFloatDef(), TEXT("Test.Float")); }
	static FNiagaraVariable Vec3Var() { return FNiagaraVariable(FNiagaraTypeDefinition::GetVec3Def(), TEXT("Test.Vec3")); }
	static FNiagaraVariable IntVar() { return FNiagaraVariable(FNiagaraTypeDefinition::GetIntDef(), TEXT("Test.Int")); }
	static FNiagaraVariable Vec4Var() { return FNiagaraVariable(FNiagaraTypeDefinition::GetVec4Def(), TEXT("Test.Vec4")); }
	static FNiagaraVariable MatrixVar() { return FNiagaraVariable(FNiagaraTypeDefinition::GetMatrix4Def(), TEXT("Test.Matrix")); }
	static FNiagaraVariable ObjectVarA() { return FNiagaraVariable(FNiagaraTypeDefinition::GetUObjectDef(), TEXT("Test.ObjectA")); }
	static FNiagaraVariable ObjectVarB() { return FNiagaraVariable(FNiagaraTypeDefinition::GetUObjectDef(), TEXT("Test.ObjectB")); }

	static FNiagaraVariable MakeCurveVar(const TCHAR* Name)
	{
		return FNiagaraVariable(FNiagaraTypeDefinition(UNiagaraDataInterfaceCurve::StaticClass()), Name);
	}

	static const FVector3f Vec3Value(1.5f, -2.25f, 1000.0f);
	static const FVector4f Vec4Value(-1.0f, 0.125f, 3.0f, 77.0f);

	static FMatrix44f MakeMatrixValue()
	{
		FMatrix44f Value;
		for (int32 Row = 0; Row < 4; ++Row)
		{
			for (int32 Column = 0; Column < 4; ++Column)
			{
				Value.M[Row][Column] = float(Row * 4 + Column) + 0.5f;
			}
		}
		return Value;
	}

	struct FExpectedValueParam
	{
		FNiagaraVariable Variable;
		int32 SizeInBytes;
	};

	/**
	 * Value parameters must tile the data buffer exactly: the first at offset 0, each next one directly after the previous, and the
	 * buffer ending with the last. Sizes come from the C++ types the caller passes, not from the store's own type registry.
	 */
	static void TestPackedLayout(FAutomationTestBase& Test, const FString& What, const FNiagaraParameterStore& Store, TArray<FExpectedValueParam> Expected)
	{
		for (const FExpectedValueParam& Param : Expected)
		{
			if (!Test.TestNotEqual(FString::Printf(TEXT("%s: %s is present"), *What, *Param.Variable.GetName().ToString()), Store.IndexOf(Param.Variable), (int32)INDEX_NONE))
			{
				return;
			}
		}

		Expected.Sort([&Store](const FExpectedValueParam& Lhs, const FExpectedValueParam& Rhs) { return Store.IndexOf(Lhs.Variable) < Store.IndexOf(Rhs.Variable); });

		int32 NextOffset = 0;
		for (const FExpectedValueParam& Param : Expected)
		{
			Test.TestEqual(FString::Printf(TEXT("%s: %s starts where the previous value ends"), *What, *Param.Variable.GetName().ToString()), Store.IndexOf(Param.Variable), NextOffset);
			NextOffset = Store.IndexOf(Param.Variable) + Param.SizeInBytes;
		}
		Test.TestEqual(FString::Printf(TEXT("%s: the data buffer holds exactly the remaining values"), *What), Store.GetParameterDataArray().Num(), NextOffset);
	}

	static void TestVMSlack(FAutomationTestBase& Test, const FString& What, const FNiagaraParameterStore& Store)
	{
		const int32 DataBytes = Store.GetParameterDataArray().Num();
		const int32 RequiredCapacity = ((DataBytes + VMRegisterBytes - 1) / VMRegisterBytes) * VMRegisterBytes + VMRegisterBytes;
		Test.TestTrue(FString::Printf(TEXT("%s: capacity %d covers the VM's padded read of %d bytes"), *What, Store.GetParameterDataArray().Max(), RequiredCapacity), Store.GetParameterDataArray().Max() >= RequiredCapacity);
	}

	/** Fills a store with float, vec3 and int values in that order, so the expected append offsets are 0, 4 and 16. */
	static void AddFloatVec3Int(FNiagaraParameterStore& Store)
	{
		Store.AddParameter(FloatVar());
		Store.AddParameter(Vec3Var());
		Store.AddParameter(IntVar());
		Store.SetParameterValue(4.5f, FloatVar());
		Store.SetParameterValue(Vec3Value, Vec3Var());
		Store.SetParameterValue(int32(-12345), IntVar());
	}

	static void TestFloatVec3IntValues(FAutomationTestBase& Test, const FString& What, const FNiagaraParameterStore& Store, bool bExpectFloat, bool bExpectVec3, bool bExpectInt)
	{
		if (bExpectFloat)
		{
			Test.TestEqual(FString::Printf(TEXT("%s: float value kept"), *What), Store.GetParameterValue<float>(FloatVar()), 4.5f);
		}
		if (bExpectVec3)
		{
			Test.TestEqual(FString::Printf(TEXT("%s: vec3 value kept"), *What), Store.GetParameterValue<FVector3f>(Vec3Var()), Vec3Value);
		}
		if (bExpectInt)
		{
			Test.TestEqual(FString::Printf(TEXT("%s: int value kept"), *What), Store.GetParameterValue<int32>(IntVar()), int32(-12345));
		}
	}
}

BEGIN_DEFINE_SPEC(FNiagaraParameterStoreSpec, "Niagara.Runtime.ParameterStore",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
END_DEFINE_SPEC(FNiagaraParameterStoreSpec)

void FNiagaraParameterStoreSpec::Define()
{
	using namespace UE::Niagara::ParameterStoreCoreTests;

	Describe(TEXT("AddParameter"), [this]()
	{
		It(TEXT("appends each value after the existing data so earlier offsets never move"), [this]()
		{
			FNiagaraParameterStore Store;
			int32 FloatOffset = INDEX_NONE;
			int32 Vec3Offset = INDEX_NONE;
			int32 IntOffset = INDEX_NONE;
			TestTrue(TEXT("Float was added"), Store.AddParameter(FloatVar(), true, true, &FloatOffset));
			TestTrue(TEXT("Vec3 was added"), Store.AddParameter(Vec3Var(), true, true, &Vec3Offset));
			TestTrue(TEXT("Int was added"), Store.AddParameter(IntVar(), true, true, &IntOffset));

			TestEqual(TEXT("Float sits at the start of the buffer"), FloatOffset, 0);
			TestEqual(TEXT("Vec3 follows the float"), Vec3Offset, int32(sizeof(float)));
			TestEqual(TEXT("Int follows the vec3"), IntOffset, int32(sizeof(float) + sizeof(FVector3f)));
			TestEqual(TEXT("IndexOf agrees with the reported float offset"), Store.IndexOf(FloatVar()), FloatOffset);
			TestEqual(TEXT("IndexOf agrees with the reported int offset"), Store.IndexOf(IntVar()), IntOffset);
			TestEqual(TEXT("Buffer size is the sum of the value sizes"), Store.GetParameterDataArray().Num(), int32(sizeof(float) + sizeof(FVector3f) + sizeof(int32)));
			TestEqual(TEXT("Store reports three parameters"), Store.Num(), 3);
		});

		It(TEXT("does not duplicate an existing parameter and reports its offset"), [this]()
		{
			FNiagaraParameterStore Store;
			AddFloatVec3Int(Store);
			int32 Offset = INDEX_NONE;
			TestFalse(TEXT("Adding an existing parameter reports nothing added"), Store.AddParameter(Vec3Var(), true, true, &Offset));
			TestEqual(TEXT("The existing offset is reported"), Offset, int32(sizeof(float)));
			TestEqual(TEXT("Parameter count is unchanged"), Store.Num(), 3);
			TestFloatVec3IntValues(*this, TEXT("After the duplicate add"), Store, true, true, true);
		});

		It(TEXT("zero initialises a value added without data"), [this]()
		{
			FNiagaraParameterStore Store;
			Store.AddParameter(Vec4Var());
			TestEqual(TEXT("New vec4 reads zero"), Store.GetParameterValue<FVector4f>(Vec4Var()), FVector4f(0.0f, 0.0f, 0.0f, 0.0f));
		});

		It(TEXT("keeps capacity for the VM's padded read after each layout change"), [this]()
		{
			FNiagaraParameterStore Store;
			Store.AddParameter(FloatVar());
			TestVMSlack(*this, TEXT("One float"), Store);
			Store.AddParameter(MatrixVar());
			TestVMSlack(*this, TEXT("Float and matrix"), Store);
			Store.AddParameter(Vec3Var());
			TestVMSlack(*this, TEXT("Float, matrix and vec3"), Store);
			Store.RemoveParameter(MatrixVar());
			TestVMSlack(*this, TEXT("After removing the matrix"), Store);
		});
	});

	Describe(TEXT("SetParameterValue"), [this]()
	{
		It(TEXT("round trips every value type without one write touching another"), [this]()
		{
			FNiagaraParameterStore Store;
			const FMatrix44f MatrixValue = MakeMatrixValue();
			TestTrue(TEXT("Set with add creates the float"), Store.SetParameterValue(4.5f, FloatVar(), true));
			TestTrue(TEXT("Set with add creates the matrix"), Store.SetParameterValue(MatrixValue, MatrixVar(), true));
			TestTrue(TEXT("Set with add creates the vec4"), Store.SetParameterValue(Vec4Value, Vec4Var(), true));
			TestTrue(TEXT("Set with add creates the int"), Store.SetParameterValue(int32(-12345), IntVar(), true));

			TestEqual(TEXT("Float reads back"), Store.GetParameterValue<float>(FloatVar()), 4.5f);
			const FMatrix44f StoredMatrix = Store.GetParameterValue<FMatrix44f>(MatrixVar());
			for (int32 Row = 0; Row < 4; ++Row)
			{
				for (int32 Column = 0; Column < 4; ++Column)
				{
					TestTrue(FString::Printf(TEXT("Matrix [%d][%d] reads back"), Row, Column), StoredMatrix.M[Row][Column] == MatrixValue.M[Row][Column]);
				}
			}
			TestEqual(TEXT("Vec4 reads back"), Store.GetParameterValue<FVector4f>(Vec4Var()), Vec4Value);
			TestEqual(TEXT("Int reads back"), Store.GetParameterValue<int32>(IntVar()), int32(-12345));
			TestPackedLayout(*this, TEXT("Four value types"), Store, { {FloatVar(), sizeof(float)}, {MatrixVar(), sizeof(FMatrix44f)}, {Vec4Var(), sizeof(FVector4f)}, {IntVar(), sizeof(int32)} });
		});

		It(TEXT("without add leaves a missing parameter missing"), [this]()
		{
			FNiagaraParameterStore Store;
			TestFalse(TEXT("Set without add reports failure"), Store.SetParameterValue(4.5f, FloatVar(), false));
			TestEqual(TEXT("Nothing was added"), Store.Num(), 0);
			TestFalse(TEXT("The optional getter reports no value"), Store.GetParameterOptionalValue<float>(FloatVar()).IsSet());
		});

		It(TEXT("does not match a parameter of the same name but another type"), [this]()
		{
			FNiagaraParameterStore Store;
			Store.SetParameterValue(4.5f, FloatVar(), true);
			const FNiagaraVariable SameNameInt(FNiagaraTypeDefinition::GetIntDef(), FloatVar().GetName());
			TestEqual(TEXT("The int lookup does not find the float"), Store.IndexOf(SameNameInt), (int32)INDEX_NONE);
		});
	});

	Describe(TEXT("RemoveParameter"), [this]()
	{
		It(TEXT("keeps the other values and repacks the buffer"), [this]()
		{
			FNiagaraParameterStore Store;
			AddFloatVec3Int(Store);
			TestTrue(TEXT("Vec3 was removed"), Store.RemoveParameter(Vec3Var()));

			TestEqual(TEXT("Removed parameter is gone"), Store.IndexOf(Vec3Var()), (int32)INDEX_NONE);
			TestEqual(TEXT("Two parameters remain"), Store.Num(), 2);
			TestFloatVec3IntValues(*this, TEXT("After removing the vec3"), Store, true, false, true);
			TestPackedLayout(*this, TEXT("After removing the vec3"), Store, { {FloatVar(), sizeof(float)}, {IntVar(), sizeof(int32)} });
		});

		It(TEXT("reports false for a parameter it does not hold"), [this]()
		{
			FNiagaraParameterStore Store;
			AddFloatVec3Int(Store);
			TestFalse(TEXT("Removing an absent parameter reports false"), Store.RemoveParameter(Vec4Var()));
			TestFloatVec3IntValues(*this, TEXT("After the no-op remove"), Store, true, true, true);
		});

		It(TEXT("keeps the remaining objects and data interfaces findable"), [this]()
		{
			TStrongObjectPtr<UObject> ObjectA(NewObject<UNiagaraDataInterfaceCurve>(GetTransientPackage(), NAME_None, RF_Transient));
			TStrongObjectPtr<UObject> ObjectB(NewObject<UNiagaraDataInterfaceCurve>(GetTransientPackage(), NAME_None, RF_Transient));
			TStrongObjectPtr<UNiagaraDataInterfaceCurve> CurveA(NewObject<UNiagaraDataInterfaceCurve>(GetTransientPackage(), NAME_None, RF_Transient));
			TStrongObjectPtr<UNiagaraDataInterfaceCurve> CurveB(NewObject<UNiagaraDataInterfaceCurve>(GetTransientPackage(), NAME_None, RF_Transient));
			const FNiagaraVariable CurveVarA = MakeCurveVar(TEXT("Test.CurveA"));
			const FNiagaraVariable CurveVarB = MakeCurveVar(TEXT("Test.CurveB"));

			FNiagaraParameterStore Store;
			Store.AddParameter(ObjectVarA(), false);
			Store.AddParameter(ObjectVarB(), false);
			Store.AddParameter(CurveVarA, false);
			Store.AddParameter(CurveVarB, false);
			Store.SetUObject(ObjectA.Get(), ObjectVarA());
			Store.SetUObject(ObjectB.Get(), ObjectVarB());
			Store.SetDataInterface(CurveA.Get(), CurveVarA);
			Store.SetDataInterface(CurveB.Get(), CurveVarB);

			Store.RemoveParameter(ObjectVarA());
			Store.RemoveParameter(CurveVarA);

			TestEqual(TEXT("One object slot remains"), Store.GetUObjects().Num(), 1);
			TestEqual(TEXT("One data interface slot remains"), Store.GetDataInterfaces().Num(), 1);
			TestTrue(TEXT("The remaining object is still found by variable"), Store.GetUObject(ObjectVarB()) == ObjectB.Get());
			TestTrue(TEXT("The remaining data interface is still found by variable"), Store.GetDataInterface(CurveVarB) == CurveB.Get());
			const FNiagaraVariableBase* FoundVariable = Store.FindVariableFromDataInterface(CurveB.Get());
			TestTrue(TEXT("The remaining data interface maps back to its variable"), FoundVariable != nullptr && *FoundVariable == CurveVarB);
		});
	});

	Describe(TEXT("RenameParameter"), [this]()
	{
		It(TEXT("moves the value to the new name and notifies"), [this]()
		{
			FNiagaraParameterStore Store;
			AddFloatVec3Int(Store);
			const FName NewName(TEXT("Test.RenamedVec3"));
			const FNiagaraVariable RenamedVar(FNiagaraTypeDefinition::GetVec3Def(), NewName);

			int32 RenameCount = 0;
			FName ReportedNewName;
			FDelegateHandle Handle = Store.OnParameterRenamed().AddLambda([&RenameCount, &ReportedNewName](FNiagaraVariable, FName InNewName)
			{
				++RenameCount;
				ReportedNewName = InNewName;
			});
			Store.RenameParameter(Vec3Var(), NewName);
			Store.OnParameterRenamed().Remove(Handle);

			TestEqual(TEXT("Old name is gone"), Store.IndexOf(Vec3Var()), (int32)INDEX_NONE);
			TestEqual(TEXT("Renamed parameter keeps its value"), Store.GetParameterValue<FVector3f>(RenamedVar), Vec3Value);
			TestEqual(TEXT("Parameter count is unchanged"), Store.Num(), 3);
			TestFloatVec3IntValues(*this, TEXT("After the rename"), Store, true, false, true);
			TestPackedLayout(*this, TEXT("After the rename"), Store, { {FloatVar(), sizeof(float)}, {RenamedVar, sizeof(FVector3f)}, {IntVar(), sizeof(int32)} });
			TestEqual(TEXT("The rename was broadcast once"), RenameCount, 1);
			TestEqual(TEXT("The broadcast carries the new name"), ReportedNewName, NewName);
		});

		It(TEXT("onto an existing parameter of the same type keeps the existing value and drops the renamed one"), [this]()
		{
			FNiagaraParameterStore Store;
			AddFloatVec3Int(Store);
			const FNiagaraVariable ExistingFloat(FNiagaraTypeDefinition::GetFloatDef(), TEXT("Test.OtherFloat"));
			Store.SetParameterValue(9.0f, ExistingFloat, true);

			Store.RenameParameter(FloatVar(), ExistingFloat.GetName());

			TestEqual(TEXT("The renamed parameter is gone"), Store.IndexOf(FloatVar()), (int32)INDEX_NONE);
			TestEqual(TEXT("The existing parameter keeps its own value"), Store.GetParameterValue<float>(ExistingFloat), 9.0f);
			TestEqual(TEXT("No duplicate was created"), Store.Num(), 3);
			TestFloatVec3IntValues(*this, TEXT("After the rename"), Store, false, true, true);
		});
	});

	Describe(TEXT("ChangeParameterType"), [this]()
	{
		It(TEXT("keeps the stored bytes under the new type"), [this]()
		{
			FNiagaraParameterStore Store;
			AddFloatVec3Int(Store);
			Store.ChangeParameterType(FloatVar(), FNiagaraTypeDefinition::GetIntDef());

			const FNiagaraVariable AsInt(FNiagaraTypeDefinition::GetIntDef(), FloatVar().GetName());
			const float OriginalValue = 4.5f;
			int32 ExpectedBits = 0;
			FMemory::Memcpy(&ExpectedBits, &OriginalValue, sizeof(int32));
			TestEqual(TEXT("The parameter is no longer found as a float"), Store.IndexOf(FloatVar()), (int32)INDEX_NONE);
			TestEqual(TEXT("The parameter is found as an int at its old offset"), Store.IndexOf(AsInt), 0);
			TestEqual(TEXT("The bytes are unchanged"), Store.GetParameterValue<int32>(AsInt), ExpectedBits);
			TestFloatVec3IntValues(*this, TEXT("After the type change"), Store, false, true, true);
		});
	});

	Describe(TEXT("CopyParametersTo"), [this]()
	{
		It(TEXT("with only add adds missing parameters and leaves existing values alone"), [this]()
		{
			FNiagaraParameterStore Source;
			AddFloatVec3Int(Source);

			FNiagaraParameterStore Dest;
			Dest.SetParameterValue(-1.0f, FloatVar(), true);
			Source.CopyParametersTo(Dest, true);

			TestEqual(TEXT("Existing destination value was not overwritten"), Dest.GetParameterValue<float>(FloatVar()), -1.0f);
			TestNotEqual(TEXT("Missing vec3 was added"), Dest.IndexOf(Vec3Var()), (int32)INDEX_NONE);
			TestNotEqual(TEXT("Missing int was added"), Dest.IndexOf(IntVar()), (int32)INDEX_NONE);
			TestEqual(TEXT("Added vec3 does not take the source value"), Dest.GetParameterValue<FVector3f>(Vec3Var()), FVector3f::ZeroVector);
		});

		It(TEXT("without only add writes every source value"), [this]()
		{
			FNiagaraParameterStore Source;
			AddFloatVec3Int(Source);

			FNiagaraParameterStore Dest;
			Dest.SetParameterValue(-1.0f, FloatVar(), true);
			Dest.SetParameterValue(Vec4Value, Vec4Var(), true);
			Source.CopyParametersTo(Dest, false);

			TestFloatVec3IntValues(*this, TEXT("Destination"), Dest, true, true, true);
			TestEqual(TEXT("Destination-only value is kept"), Dest.GetParameterValue<FVector4f>(Vec4Var()), Vec4Value);
		});

		It(TEXT("copies data interfaces by reference or by value as asked"), [this]()
		{
			TStrongObjectPtr<UNiagaraDataInterfaceCurve> SourceCurve(NewObject<UNiagaraDataInterfaceCurve>(GetTransientPackage(), NAME_None, RF_Transient));
			SourceCurve->Curve.AddKey(0.0f, 42.0f);
			SourceCurve->UpdateLUT();
			const FNiagaraVariable CurveVar = MakeCurveVar(TEXT("Test.Curve"));

			FNiagaraParameterStore Source;
			Source.AddParameter(CurveVar, false);
			Source.SetDataInterface(SourceCurve.Get(), CurveVar);

			FNiagaraParameterStore ByReference;
			Source.CopyParametersTo(ByReference, false, FNiagaraParameterStore::EDataInterfaceCopyMethod::Reference);
			TestTrue(TEXT("Reference copy shares the source data interface"), ByReference.GetDataInterface(CurveVar) == SourceCurve.Get());

			FNiagaraParameterStore ByValue;
			ByValue.SetOwner(GetTransientPackage());
			Source.CopyParametersTo(ByValue, false, FNiagaraParameterStore::EDataInterfaceCopyMethod::Value);
			const UNiagaraDataInterfaceCurve* CopiedCurve = Cast<UNiagaraDataInterfaceCurve>(ByValue.GetDataInterface(CurveVar));
			if (TestNotNull(TEXT("Value copy created a data interface"), CopiedCurve))
			{
				TestTrue(TEXT("Value copy is a distinct object"), CopiedCurve != SourceCurve.Get());
				TestTrue(TEXT("Value copy holds the source curve"), CopiedCurve->Curve.GetNumKeys() == 1 && CopiedCurve->Curve.Eval(0.0f) == 42.0f);
			}
		});

		It(TEXT("skips and reports an invalid parameter, copying the rest"), [this]()
		{
			FNiagaraParameterStore Source;
			AddFloatVec3Int(Source);
			const FNiagaraVariable Unnamed(FNiagaraTypeDefinition::GetFloatDef(), NAME_None);
			Source.AddParameter(Unnamed);

			FNiagaraParameterStore Dest;
			AddExpectedError(TEXT("Invalid parameter found while attempting to copy parameters"), EAutomationExpectedErrorFlags::Contains, 1);
			Source.CopyParametersTo(Dest, false);

			TestEqual(TEXT("The invalid parameter was not copied"), Dest.Num(), 3);
			TestFloatVec3IntValues(*this, TEXT("Destination"), Dest, true, true, true);
		});
	});

	Describe(TEXT("SortParameters"), [this]()
	{
		It(TEXT("keeps every parameter's value"), [this]()
		{
			FNiagaraParameterStore Store;
			Store.SetParameterValue(Vec4Value, Vec4Var(), true);
			AddFloatVec3Int(Store);
			Store.SortParameters();
			TestFloatVec3IntValues(*this, TEXT("After sorting"), Store, true, true, true);
			TestEqual(TEXT("Vec4 kept after sorting"), Store.GetParameterValue<FVector4f>(Vec4Var()), Vec4Value);
		});
	});

	Describe(TEXT("EmptyAndReset"), [this]()
	{
		for (const bool bUseReset : { false, true })
		{
			const FString Method = bUseReset ? TEXT("Reset") : TEXT("Empty");

			It(FString::Printf(TEXT("%s clears every parameter, object and data interface"), *Method), [this, bUseReset]()
			{
				TStrongObjectPtr<UNiagaraDataInterfaceCurve> Curve(NewObject<UNiagaraDataInterfaceCurve>(GetTransientPackage(), NAME_None, RF_Transient));
				const FNiagaraVariable CurveVar = MakeCurveVar(TEXT("Test.Curve"));
				FNiagaraParameterStore Store;
				AddFloatVec3Int(Store);
				Store.AddParameter(ObjectVarA(), false);
				Store.AddParameter(CurveVar, false);
				Store.SetDataInterface(Curve.Get(), CurveVar);

				if (bUseReset)
				{
					Store.Reset();
				}
				else
				{
					Store.Empty();
				}

				TestEqual(TEXT("No parameters remain"), Store.Num(), 0);
				TestEqual(TEXT("No value data remains"), Store.GetParameterDataArray().Num(), 0);
				TestEqual(TEXT("No objects remain"), Store.GetUObjects().Num(), 0);
				TestEqual(TEXT("No data interfaces remain"), Store.GetDataInterfaces().Num(), 0);
				TestEqual(TEXT("The float is no longer found"), Store.IndexOf(FloatVar()), (int32)INDEX_NONE);
			});

			It(FString::Printf(TEXT("%s drops bindings only when asked"), *Method), [this, bUseReset]()
			{
				FNiagaraParameterStore KeepSource;
				FNiagaraParameterStore DropSource;
				FNiagaraParameterStore Dest;
				KeepSource.AddParameter(FloatVar());
				DropSource.AddParameter(FloatVar());
				Dest.AddParameter(FloatVar());
				KeepSource.Bind(&Dest);
				DropSource.Bind(&Dest);

				if (bUseReset)
				{
					KeepSource.Reset(false);
					DropSource.Reset(true);
				}
				else
				{
					KeepSource.Empty(false);
					DropSource.Empty(true);
				}

				TestTrue(TEXT("The store cleared without bindings is still a source of the destination"), Dest.GetSourceParameterStores().Contains(&KeepSource));
				TestFalse(TEXT("The store cleared with bindings is no longer a source of the destination"), Dest.GetSourceParameterStores().Contains(&DropSource));
				KeepSource.UnbindAll();
			});
		}
	});

	Describe(TEXT("ObjectsAndDataInterfaces"), [this]()
	{
		It(TEXT("are found by variable and by index"), [this]()
		{
			TStrongObjectPtr<UObject> Object(NewObject<UNiagaraDataInterfaceCurve>(GetTransientPackage(), NAME_None, RF_Transient));
			TStrongObjectPtr<UNiagaraDataInterfaceCurve> CurveA(NewObject<UNiagaraDataInterfaceCurve>(GetTransientPackage(), NAME_None, RF_Transient));
			TStrongObjectPtr<UNiagaraDataInterfaceCurve> CurveB(NewObject<UNiagaraDataInterfaceCurve>(GetTransientPackage(), NAME_None, RF_Transient));
			const FNiagaraVariable CurveVarA = MakeCurveVar(TEXT("Test.CurveA"));
			const FNiagaraVariable CurveVarB = MakeCurveVar(TEXT("Test.CurveB"));

			FNiagaraParameterStore Store;
			AddFloatVec3Int(Store);
			Store.AddParameter(CurveVarA, false);
			Store.AddParameter(ObjectVarA(), false);
			Store.AddParameter(CurveVarB, false);
			Store.SetDataInterface(CurveA.Get(), CurveVarA);
			Store.SetDataInterface(CurveB.Get(), CurveVarB);
			Store.SetUObject(Object.Get(), ObjectVarA());

			TestTrue(TEXT("Curve A found by variable"), Store.GetDataInterface(CurveVarA) == CurveA.Get());
			TestTrue(TEXT("Curve B found by variable"), Store.GetDataInterface(CurveVarB) == CurveB.Get());
			TestTrue(TEXT("Object found by variable"), Store.GetUObject(ObjectVarA()) == Object.Get());
			TestTrue(TEXT("Curve B found by its index"), Store.GetDataInterface(Store.IndexOf(CurveVarB)) == CurveB.Get());
			const FNiagaraVariableBase* VariableOfA = Store.FindVariableFromDataInterfaceIndex(Store.IndexOf(CurveVarA));
			TestTrue(TEXT("Curve A's index maps back to its variable"), VariableOfA != nullptr && *VariableOfA == CurveVarA);
			const FNiagaraVariableBase* VariableOfB = Store.FindVariableFromDataInterface(CurveB.Get());
			TestTrue(TEXT("Curve B maps back to its variable"), VariableOfB != nullptr && *VariableOfB == CurveVarB);
			TestEqual(TEXT("Objects and data interfaces take no value data"), Store.GetParameterDataArray().Num(), int32(sizeof(float) + sizeof(FVector3f) + sizeof(int32)));
		});
	});

	Describe(TEXT("OnChanged"), [this]()
	{
		It(TEXT("fires for value and layout changes, and not while suppressed or after removal"), [this]()
		{
			FNiagaraParameterStore Store;
			Store.AddParameter(FloatVar());
			int32 ChangeCount = 0;
			const FDelegateHandle Handle = Store.AddOnChangedHandler(FNiagaraParameterStore::FOnChanged::FDelegate::CreateLambda([&ChangeCount]() { ++ChangeCount; }));

			Store.SetParameterValue(1.0f, FloatVar());
			TestGreaterThan(TEXT("A value write notifies"), ChangeCount, 0);

			ChangeCount = 0;
			Store.AddParameter(IntVar());
			TestGreaterThan(TEXT("Adding a parameter notifies"), ChangeCount, 0);

			ChangeCount = 0;
			{
				FNiagaraParameterStore::FScopedSuppressOnChanged Suppress(Store);
				Store.SetParameterValue(2.0f, FloatVar());
			}
			TestEqual(TEXT("A suppressed write does not notify"), ChangeCount, 0);

			Store.RemoveOnChangedHandler(Handle);
			Store.SetParameterValue(3.0f, FloatVar());
			TestEqual(TEXT("A removed handler is not called"), ChangeCount, 0);
		});

		It(TEXT("reports the changed parameter for a typed write"), [this]()
		{
			FNiagaraParameterStore Store;
			AddFloatVec3Int(Store);
			TArray<FNiagaraVariableBase> Reported;
			const FDelegateHandle Handle = Store.OnParameterValueChanged().AddLambda([&Reported](FNiagaraVariableBase Parameter) { Reported.Add(Parameter); });
			Store.SetParameterValue(int32(7), IntVar());
			Store.OnParameterValueChanged().Remove(Handle);

			if (TestEqual(TEXT("One value change was reported"), Reported.Num(), 1))
			{
				TestTrue(TEXT("The reported parameter is the one written"), Reported[0] == IntVar());
			}
		});
	});
}

#endif // WITH_DEV_AUTOMATION_TESTS && WITH_EDITOR
