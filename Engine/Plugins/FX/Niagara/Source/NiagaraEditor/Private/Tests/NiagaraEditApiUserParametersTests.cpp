// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Misc/AutomationTest.h"

#if WITH_DEV_AUTOMATION_TESTS

#include "EditApi/NiagaraEditApiLiterals.h"
#include "EditApi/NiagaraEditApiUserParameters.h"
#include "Editor.h"
#include "Editor/TransBuffer.h"
#include "NiagaraDataInterfaceCurve.h"
#include "NiagaraEditorTestUtilities.h"
#include "NiagaraEmitter.h"
#include "NiagaraSystem.h"
#include "NiagaraUserRedirectionParameterStore.h"
#include "ScopedTransaction.h"
#include "UObject/StrongObjectPtr.h"
#include "UObject/UObjectGlobals.h"

BEGIN_DEFINE_SPEC(FNiagaraEditApiUserParametersSpec, "Niagara.Editor.EditApi.UserParameters",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
	TStrongObjectPtr<UNiagaraEmitter> Emitter;
	TStrongObjectPtr<UNiagaraSystem> System;
	TStrongObjectPtr<UNiagaraEditApiLiterals> Literals;
	TStrongObjectPtr<UNiagaraEditApiUserParameters> Parameters;
	TStrongObjectPtr<UTransactor> OriginalTransactor;
	TStrongObjectPtr<UTransBuffer> Transactions;
	FNiagaraApiVariableDescriptor Variable;
END_DEFINE_SPEC(FNiagaraEditApiUserParametersSpec)

void FNiagaraEditApiUserParametersSpec::Define()
{
	BeforeEach([this]()
	{
		OriginalTransactor.Reset(GEditor->Trans.Get());
		Transactions.Reset(CastChecked<UTransBuffer>(GEditor->CreateTrans()));
		GEditor->Trans = Transactions.Get();
		Emitter.Reset(FNiagaraEditorTestUtilities::CreateEmptyTestEmitter());
		System.Reset(FNiagaraEditorTestUtilities::CreateTestSystemForEmitter(Emitter.Get()));
		Literals.Reset(NewObject<UNiagaraEditApiLiterals>());
		Parameters.Reset(NewObject<UNiagaraEditApiUserParameters>());
		Variable = FNiagaraApiVariableDescriptor::FromVariable(FNiagaraVariableBase(FNiagaraTypeDefinition::GetFloatDef(), FName("User.Intensity")));
	});

	AfterEach([this]()
	{
		System->KillAllActiveCompilations();
		Parameters.Reset();
		Literals.Reset();
		System.Reset();
		Emitter.Reset();
		GEditor->Trans = OriginalTransactor.Get();
		Transactions.Reset();
		OriginalTransactor.Reset();
	});

	It("Creates a default atomically and supports a composed value edit", [this]()
	{
		Parameters->CreateUserParameter(System.Get(), Variable, Literals->MakeFloat(1.0f));
		TestEqual(TEXT("Create produces one transaction"), Transactions->GetQueueLength(), 1);
		TestEqual(TEXT("Initial value is readable"), Literals->GetFloat(Parameters->GetUserParameter(System.Get(), Variable)), 1.0f);
		TestTrue(TEXT("Undo creation"), GEditor->UndoTransaction());
		TestTrue(TEXT("No parameter remains after undo"), Parameters->GetUserParameters(System.Get()).IsEmpty());
		TestTrue(TEXT("Redo creation"), GEditor->RedoTransaction());
		TestEqual(TEXT("Redo includes initial value"), Literals->GetFloat(Parameters->GetUserParameter(System.Get(), Variable)), 1.0f);
		{
			const FScopedTransaction Outer(NSLOCTEXT("NiagaraEditApiUserParametersTests", "ValueEdits", "Edit parameter values"));
			Parameters->SetUserParameter(System.Get(), Variable, Literals->MakeFloat(2.0f), false);
			Parameters->SetUserParameter(System.Get(), Variable, Literals->MakeFloat(3.0f), false);
		}
		TestTrue(TEXT("Undo composed edits"), GEditor->UndoTransaction());
		TestEqual(TEXT("Outer transaction restores the value"), Literals->GetFloat(Parameters->GetUserParameter(System.Get(), Variable)), 1.0f);
	});

	It("Renames and removes through the editor path without manufacturing transactions", [this]()
	{
		Parameters->CreateUserParameter(System.Get(), Variable, Literals->MakeFloat(7.0f), false);
		const FNiagaraApiVariableDescriptor Renamed = Parameters->RenameUserParameter(System.Get(), Variable, FName("User.Strength"), false);
		TestEqual(TEXT("Rename returns the new name"), Renamed.Name, FName("User.Strength"));
		TestEqual(TEXT("Rename preserves the default"), Literals->GetFloat(Parameters->GetUserParameter(System.Get(), Renamed)), 7.0f);
		Parameters->RemoveUserParameter(System.Get(), Renamed, false);
		TestTrue(TEXT("Removed parameter no longer enumerates"), Parameters->GetUserParameters(System.Get()).IsEmpty());
		TestEqual(TEXT("No transaction was created"), Transactions->GetQueueLength(), 0);
	});

	It("Rejects missing parameters, collisions and equal-size semantic mismatches before mutation", [this]()
	{
		Parameters->SetUserParameter(System.Get(), Variable, Literals->MakeFloat(9.0f));
		TestTrue(TEXT("Set did not create"), Parameters->GetUserParameters(System.Get()).IsEmpty());
		Parameters->CreateUserParameter(System.Get(), Variable, Literals->MakeFloat(5.0f), false);
		FNiagaraApiVariableDescriptor OtherType = Variable;
		OtherType.Type = Literals->MakeInt(3).Type;
		Parameters->CreateUserParameter(System.Get(), OtherType, Literals->MakeInt(3));
		Parameters->SetUserParameter(System.Get(), Variable, Literals->MakeInt(3));
		FNiagaraApiVariableDescriptor Existing = Variable;
		Existing.Name = FName("User.Other");
		Parameters->CreateUserParameter(System.Get(), Existing, Literals->MakeFloat(11.0f), false);
		Parameters->RenameUserParameter(System.Get(), Variable, Existing.Name);
		TestEqual(TEXT("Original value survives rejection"), Literals->GetFloat(Parameters->GetUserParameter(System.Get(), Variable)), 5.0f);
		TestEqual(TEXT("Other value survives rejection"), Literals->GetFloat(Parameters->GetUserParameter(System.Get(), Existing)), 11.0f);
		TestEqual(TEXT("Rejected mutations did not transact"), Transactions->GetQueueLength(), 0);
	});

	It("Rejects static and non-static descriptors for the other stored type", [this]()
	{
		const FNiagaraTypeDefinition IntType = FNiagaraTypeDefinition::GetIntDef();
		const FNiagaraTypeDefinition StoredTypes[] = { IntType, IntType.ToStaticDef() };
		for (const FNiagaraTypeDefinition& StoredType : StoredTypes)
		{
			FNiagaraVariable Stored(StoredType, FName("User.ExactType"));
			Stored.SetValue<int32>(7);
			FNiagaraUserRedirectionParameterStore& Store = System->GetExposedParameters();
			Store.AddParameter(Stored);
			const FNiagaraTypeDefinition OtherType = StoredType.IsStatic() ? IntType : IntType.ToStaticDef();
			const FNiagaraApiVariableDescriptor Wrong = FNiagaraApiVariableDescriptor::FromVariable(FNiagaraVariableBase(OtherType, Stored.GetName()));
			const FNiagaraApiLiteral Read = Parameters->GetUserParameter(System.Get(), Wrong);
			FNiagaraTypeDefinition ReadType;
			FNiagaraVariant ReadValue;
			FString Error;
			TestFalse(TEXT("The other staticness cannot read the stored value"), Read.ToNative(ReadType, ReadValue, Error));
			const int32 Replacement = 9;
			Parameters->SetUserParameter(System.Get(), Wrong, FNiagaraApiLiteral(OtherType, FNiagaraVariant(&Replacement, sizeof(Replacement))));
			TestTrue(TEXT("The other staticness cannot rename the parameter"), Parameters->RenameUserParameter(System.Get(), Wrong, FName("User.WrongType")).Name.IsNone());
			Parameters->RemoveUserParameter(System.Get(), Wrong);
			TestEqual(TEXT("Rejected operations preserve the parameter"), Parameters->GetUserParameters(System.Get()).Num(), 1);
			TestEqual(TEXT("Rejected operations preserve the default"), Store.GetParameterValue<int32>(Stored), 7);
			TestEqual(TEXT("Rejected operations do not transact"), Transactions->GetQueueLength(), 0);
			Store.RemoveParameter(Stored);
		}
	});

	It("Protects both defaults when a legacy short name shadows an exact name", [this]()
	{
		const FNiagaraTypeDefinition Type = FNiagaraTypeDefinition::GetFloatDef();
		FNiagaraVariable Shallow(Type, Variable.Name);
		FNiagaraVariable Nested(Type, FName("User.User.Intensity"));
		Shallow.SetValue(3.0f);
		Nested.SetValue(8.0f);
		FNiagaraUserRedirectionParameterStore& Store = System->GetExposedParameters();
		Store.AddParameter(Shallow);
		Store.AddParameter(Nested);
		TestEqual(TEXT("Runtime lookup follows the existing short-name redirect"), Store.GetParameterValue<float>(Shallow), 8.0f);

		const FNiagaraApiLiteral Read = Parameters->GetUserParameter(System.Get(), Variable);
		FNiagaraTypeDefinition ReadType;
		FNiagaraVariant ReadValue;
		FString Error;
		TestFalse(TEXT("An ambiguous descriptor cannot read the other default"), Read.ToNative(ReadType, ReadValue, Error));
		Parameters->SetUserParameter(System.Get(), Variable, Literals->MakeFloat(17.0f));
		TestTrue(TEXT("An ambiguous source cannot be renamed"), Parameters->RenameUserParameter(System.Get(), Variable, FName("User.Renamed")).Name.IsNone());
		Parameters->RemoveUserParameter(System.Get(), Variable);
		TestEqual(TEXT("Both parameters remain exposed"), Parameters->GetUserParameters(System.Get()).Num(), 2);
		TestEqual(TEXT("Shallow default survives through its runtime short name"), Store.GetParameterValue<float>(FNiagaraVariableBase(Type, FName("Intensity"))), 3.0f);
		TestEqual(TEXT("Nested default survives all rejected operations"), Store.GetParameterValue<float>(Nested), 8.0f);
		TestEqual(TEXT("Rejected operations create no undo entries"), Transactions->GetQueueLength(), 0);
	});

	It("Preserves position precision without permitting vector conversion", [this]()
	{
		const FVector Position(1000000000.125, -2000000000.25, 3000000000.5);
		const FNiagaraApiLiteral Value = Literals->MakePosition(Position);
		Variable.Type = Value.Type;
		Parameters->CreateUserParameter(System.Get(), Variable, Value);
		TestEqual(TEXT("Authored position round trips"), Literals->GetPosition(Parameters->GetUserParameter(System.Get(), Variable)), Position, 0.0);
		const int32 TransactionCount = Transactions->GetQueueLength();
		Parameters->SetUserParameter(System.Get(), Variable, Literals->MakeVector(FVector(1.0, 2.0, 3.0)));
		TestEqual(TEXT("A vector literal cannot overwrite a position"), Literals->GetPosition(Parameters->GetUserParameter(System.Get(), Variable)), Position, 0.0);
		TestEqual(TEXT("Rejected vector write does not transact"), Transactions->GetQueueLength(), TransactionCount);
	});

	It("Renames positions without losing authored values through undo and removal", [this]()
	{
		const FVector Position(1000000000.125, -2000000000.25, 3000000000.5);
		const FNiagaraApiLiteral Value = Literals->MakePosition(Position);
		Variable.Type = Value.Type;
		Parameters->CreateUserParameter(System.Get(), Variable, Value, false);
		const FNiagaraApiVariableDescriptor Renamed = Parameters->RenameUserParameter(System.Get(), Variable, FName("User.RenamedPosition"));
		TestEqual(TEXT("Rename preserves the authored position"), Literals->GetPosition(Parameters->GetUserParameter(System.Get(), Renamed)), Position, 0.0);
		TestNull(TEXT("Rename removes the old authored position"), System->GetExposedParameters().GetPositionParameterValue(Variable.Name));
		TestTrue(TEXT("Undo position rename"), GEditor->UndoTransaction());
		TestEqual(TEXT("Undo restores the old name and authored position"), Literals->GetPosition(Parameters->GetUserParameter(System.Get(), Variable)), Position, 0.0);
		TestTrue(TEXT("Redo position rename"), GEditor->RedoTransaction());
		TestEqual(TEXT("Redo restores the renamed authored position"), Literals->GetPosition(Parameters->GetUserParameter(System.Get(), Renamed)), Position, 0.0);
		Parameters->RemoveUserParameter(System.Get(), Renamed);
		TestNull(TEXT("Removal clears authored position data"), System->GetExposedParameters().GetPositionParameterValue(Renamed.Name));
		TestTrue(TEXT("Undo position removal"), GEditor->UndoTransaction());
		TestEqual(TEXT("Undo removal restores the authored position"), Literals->GetPosition(Parameters->GetUserParameter(System.Get(), Renamed)), Position, 0.0);
		TestTrue(TEXT("Redo position removal"), GEditor->RedoTransaction());
		const FVector Replacement(4.25, 5.5, -6.75);
		Parameters->CreateUserParameter(System.Get(), Renamed, Literals->MakePosition(Replacement), false);
		TestEqual(TEXT("Recreating the name uses the new position"), Literals->GetPosition(Parameters->GetUserParameter(System.Get(), Renamed)), Replacement, 0.0);
	});

	It("Detaches DI reads and commits into the destination instance", [this]()
	{
		TStrongObjectPtr<UNiagaraDataInterfaceCurve> Source(NewObject<UNiagaraDataInterfaceCurve>());
		Source->Curve.AddKey(0.0f, 2.0f);
		FNiagaraApiLiteral Value = Literals->MakeDataInterface(Source.Get());
		Variable.Type = Value.Type;
		Parameters->CreateUserParameter(System.Get(), Variable, Value, false);
		const FNiagaraVariable Native(FNiagaraTypeDefinition(Source->GetClass()), Variable.Name);
		UNiagaraDataInterfaceCurve* Owned = CastChecked<UNiagaraDataInterfaceCurve>(System->GetExposedParameters().GetDataInterface(Native));
		TestTrue(TEXT("Create owns a different instance"), Owned != Source.Get() && Owned->GetOuter() == System.Get());
		Value = Parameters->GetUserParameter(System.Get(), Variable);
		UNiagaraDataInterfaceCurve* Detached = CastChecked<UNiagaraDataInterfaceCurve>(Literals->GetDataInterface(Value));
		Detached->Curve.UpdateOrAddKey(0.0f, 8.0f);
		TestEqual(TEXT("Editing read copy does not mutate asset"), Owned->Curve.Eval(0.0f), 2.0f);
		Parameters->SetUserParameter(System.Get(), Variable, Value);
		TestEqual(TEXT("Set retains destination identity"), System->GetExposedParameters().GetDataInterface(Native), static_cast<UNiagaraDataInterface*>(Owned));
		TestEqual(TEXT("Set commits copied data"), Owned->Curve.Eval(0.0f), 8.0f);
		TestTrue(TEXT("Undo DI edit"), GEditor->UndoTransaction());
		TestEqual(TEXT("Undo restores DI data"), Owned->Curve.Eval(0.0f), 2.0f);
	});

	It("Retains UObject references and distinguishes typed null from an invalid literal", [this]()
	{
		Variable.Type = FNiagaraApiTypeDescriptor::FromTypeDefinition(FNiagaraTypeDefinition(UNiagaraEmitter::StaticClass()));
		Parameters->CreateUserParameter(System.Get(), Variable, Literals->MakeObject(Variable.Type, Emitter.Get()), false);
		TestEqual(TEXT("Object is not duplicated"), Literals->GetObject(Parameters->GetUserParameter(System.Get(), Variable)), static_cast<UObject*>(Emitter.Get()));
		Parameters->SetUserParameter(System.Get(), Variable, Literals->MakeObject(Variable.Type, nullptr), false);
		const FNiagaraApiLiteral NullLiteral = Parameters->GetUserParameter(System.Get(), Variable);
		FNiagaraTypeDefinition ReadType;
		FNiagaraVariant ReadValue;
		FString Error;
		if (!TestTrue(TEXT("Typed null reads as a valid literal"), NullLiteral.ToNative(ReadType, ReadValue, Error)))
		{
			return;
		}
		TestTrue(TEXT("Typed null retains the declared emitter type"), ReadType == FNiagaraTypeDefinition(UNiagaraEmitter::StaticClass()));
		TestNull(TEXT("Object value remains null"), Literals->GetObject(NullLiteral));
		Parameters->SetUserParameter(System.Get(), Variable, FNiagaraApiLiteral());
		TestEqual(TEXT("Invalid literal did not transact"), Transactions->GetQueueLength(), 0);
	});
}

#endif
