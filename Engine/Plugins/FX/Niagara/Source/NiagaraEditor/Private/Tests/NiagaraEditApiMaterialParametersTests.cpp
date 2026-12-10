// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Misc/AutomationTest.h"

#if WITH_DEV_AUTOMATION_TESTS

#include "Blueprint/ScriptExceptionCapture.h"
#include "EditApi/NiagaraEditApiLiterals.h"
#include "EditApi/NiagaraEditApiParameterBindings.h"
#include "EditApi/NiagaraEditApiRenderers.h"
#include "EditApi/NiagaraEditApiSubsystem.h"
#include "Editor.h"
#include "Editor/TransBuffer.h"
#include "Engine/Texture2D.h"
#include "Logging/LogScopedVerbosityOverride.h"
#include "Materials/Material.h"
#include "Materials/MaterialBuildData.h"
#include "Materials/MaterialExpressionScalarParameter.h"
#include "Materials/MaterialExpressionStaticBoolParameter.h"
#include "Materials/MaterialExpressionTextureSampleParameter2D.h"
#include "Materials/MaterialExpressionVectorParameter.h"
#include "NiagaraEditorTestUtilities.h"
#include "NiagaraEmitter.h"
#include "NiagaraEmitterHandle.h"
#include "NiagaraLightRendererProperties.h"
#include "NiagaraRibbonRendererProperties.h"
#include "NiagaraScriptMergeManager.h"
#include "NiagaraSpriteRendererProperties.h"
#include "NiagaraSystem.h"
#include "UObject/StrongObjectPtr.h"

namespace NiagaraEditApiMaterialParametersTestsPrivate
{

/** The areas as Python reaches them, unreal.get_editor_subsystem(unreal.NiagaraEditApiSubsystem). */
UNiagaraEditApiSubsystem* Api()
{
	return GEditor->GetEditorSubsystem<UNiagaraEditApiSubsystem>();
}

template<typename TExpression>
TExpression* AddParameterExpression(UMaterial& Material, FName ParameterName)
{
	TExpression* Expression = NewObject<TExpression>(&Material);
	Expression->Material = &Material;
	Expression->ParameterName = ParameterName;
	Expression->ExpressionGUID = FGuid::NewGuid();
	Material.GetPartial<FMaterialBuildData>().GetExpressionCollection().AddExpression(Expression);
	return Expression;
}

FNiagaraApiVariableDescriptor Descriptor(const FNiagaraTypeDefinition& Type, const TCHAR* Name)
{
	return FNiagaraApiVariableDescriptor::FromVariable(FNiagaraVariableBase(Type, FName(Name)));
}

}

BEGIN_DEFINE_SPEC(FNiagaraEditApiMaterialParametersSpec, "Niagara.Editor.EditApi.MaterialParameters", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
	TStrongObjectPtr<UNiagaraEmitter> BaseEmitter;
	TStrongObjectPtr<UNiagaraSystem> System;
	TStrongObjectPtr<UMaterial> Material;
	TStrongObjectPtr<UTexture2D> Texture;
	TStrongObjectPtr<UTransactor> OriginalTransactor;
	TStrongObjectPtr<UTransBuffer> Transactions;
	FNiagaraEmitterHandle EmitterHandle;
	UNiagaraSpriteRendererProperties* Sprite = nullptr;

	FString CaptureScriptErrors(TFunction<void()>&& Call)
	{
		// The capture claims the error but ThrowScriptException still logs it, and these errors are expected.
		LOG_SCOPE_VERBOSITY_OVERRIDE(LogScript, ELogVerbosity::Error);
		FScopedScriptExceptionCapture Capture;
		FScopedScriptExceptionCapture::CallWithinScriptContext(MoveTemp(Call));
		return Capture.GetCapturedMessage();
	}

	void TestRaised(const TCHAR* What, TFunction<void()>&& Call, const FString& Needle)
	{
		const FString Error = CaptureScriptErrors(MoveTemp(Call));
		TestTrue(FString::Printf(TEXT("%s raises mentioning '%s': %s"), What, *Needle, *Error), !Error.IsEmpty() && Error.Contains(Needle));
	}

	void TestNotRaised(const TCHAR* What, TFunction<void()>&& Call)
	{
		const FString Error = CaptureScriptErrors(MoveTemp(Call));
		TestTrue(FString::Printf(TEXT("%s raises nothing: %s"), What, *Error), Error.IsEmpty());
	}

	UNiagaraEditApiParameterBindings* Bindings() const { return NiagaraEditApiMaterialParametersTestsPrivate::Api()->ParameterBindings; }
	UNiagaraEditApiRenderers* Renderers() const { return NiagaraEditApiMaterialParametersTestsPrivate::Api()->Renderers; }
	UNiagaraEditApiLiterals* Literals() const { return NiagaraEditApiMaterialParametersTestsPrivate::Api()->Literals; }

	FString LastTransactionTitle() const
	{
		const FTransaction* Transaction = Transactions->GetQueueLength() > 0 ? Transactions->GetTransaction(Transactions->GetQueueLength() - 1) : nullptr;
		return Transaction ? Transaction->GetTitle().ToString() : FString();
	}

	bool IsBound(const FNiagaraParameterBindingHandle& Handle)
	{
		return !Bindings()->GetBinding(Handle).Name.IsNone();
	}

	/** A failed read raises and returns false, so a false value is only trusted when nothing raised. */
	bool ReadBool(const TCHAR* What, const FNiagaraParameterBindingHandle& Handle)
	{
		bool bValue = false;
		TestNotRaised(What, [this, &Handle, &bValue]() { bValue = Literals()->GetBool(Bindings()->GetConstant(Handle)); });
		return bValue;
	}
END_DEFINE_SPEC(FNiagaraEditApiMaterialParametersSpec)

void FNiagaraEditApiMaterialParametersSpec::Define()
{
	using namespace NiagaraEditApiMaterialParametersTestsPrivate;

	BeforeEach([this]()
	{
		OriginalTransactor.Reset(GEditor->Trans.Get());
		Transactions.Reset(CastChecked<UTransBuffer>(GEditor->CreateTrans()));
		GEditor->Trans = Transactions.Get();

		Material.Reset(NewObject<UMaterial>(GetTransientPackage(), NAME_None, RF_Transactional));
		AddParameterExpression<UMaterialExpressionScalarParameter>(*Material, TEXT("Glow"))->DefaultValue = 2.5f;
		AddParameterExpression<UMaterialExpressionVectorParameter>(*Material, TEXT("Tint"))->DefaultValue = FLinearColor(0.25f, 0.5f, 0.75f, 1.0f);
		AddParameterExpression<UMaterialExpressionTextureSampleParameter2D>(*Material, TEXT("Mask"));
		AddParameterExpression<UMaterialExpressionStaticBoolParameter>(*Material, TEXT("UseMask"))->DefaultValue = true;
		Material->UpdateCachedExpressionData();
		Texture.Reset(NewObject<UTexture2D>(GetTransientPackage()));

		BaseEmitter.Reset(FNiagaraEditorTestUtilities::CreateEmptyTestEmitter());
		System.Reset(FNiagaraEditorTestUtilities::CreateTestSystemForEmitter(BaseEmitter.Get()));
		System->GetExposedParameters().AddParameter(FNiagaraVariable(FNiagaraTypeDefinition::GetFloatDef(), TEXT("User.Glow")), true, true);
		EmitterHandle = System->GetEmitterHandles()[0];
		Sprite = Cast<UNiagaraSpriteRendererProperties>(Renderers()->AddRenderer(System.Get(), EmitterHandle, UNiagaraSpriteRendererProperties::StaticClass()));
		if (Sprite != nullptr)
		{
			Sprite->Material = Material.Get();
		}
		Transactions->Reset(NSLOCTEXT("NiagaraEditApiMaterialParametersTests", "FixtureReady", "Material parameter edit API fixture ready"));
	});

	AfterEach([this]()
	{
		Sprite = nullptr;
		System->KillAllActiveCompilations();
		FNiagaraScriptMergeManager::Get()->ClearMergeAdapterCache();
		System.Reset();
		BaseEmitter.Reset();
		Texture.Reset();
		Material.Reset();
		GEditor->Trans = OriginalTransactor.Get();
		Transactions.Reset();
		OriginalTransactor.Reset();
	});

	It("Lists the materials' parameters, and adds one as an unbound binding holding the material's default in one undo step", [this]()
	{
		if (!TestNotNull(TEXT("The sprite is added"), Sprite))
		{
			return;
		}

		const TArray<FNiagaraApiMaterialParameterDescriptor> Listed = Renderers()->GetMaterialParameters(Sprite);
		TArray<FString> Described;
		for (const FNiagaraApiMaterialParameterDescriptor& Parameter : Listed)
		{
			Described.Add(FString::Printf(TEXT("%s:%s%s"), *Parameter.Name.ToString(), *Parameter.ParameterType, Parameter.bAdded ? TEXT("+") : TEXT("")));
		}
		TestEqual(TEXT("Each parameter is listed by name with its type, none added"), FString::Join(Described, TEXT(" ")), FString(TEXT("Glow:Scalar Mask:Texture Tint:Vector UseMask:StaticSwitch")));

		const int32 QueueLength = Transactions->GetQueueLength();
		const FNiagaraParameterBindingHandle Glow = Renderers()->AddMaterialParameter(Sprite, TEXT("Glow"));
		TestTrue(TEXT("The handle addresses one of the renderer's bindings"), Glow.Owner == Sprite && Bindings()->GetBindings(Sprite).Contains(Glow));
		TestFalse(TEXT("It starts unbound"), IsBound(Glow));
		TestEqual(TEXT("Holding the material's default"), Literals()->GetFloat(Bindings()->GetConstant(Glow)), 2.5f);
		TestEqual(TEXT("In one undo step"), Transactions->GetQueueLength(), QueueLength + 1);
		TestTrue(TEXT("Titled with the parameter"), LastTransactionTitle().Contains(TEXT("Glow")));

		TestTrue(TEXT("Adding it again returns the same entry"), Renderers()->AddMaterialParameter(Sprite, TEXT("Glow")) == Glow);
		TestEqual(TEXT("Without another undo step"), Transactions->GetQueueLength(), QueueLength + 1);
		const TArray<FNiagaraApiMaterialParameterDescriptor> ListedAfterAdd = Renderers()->GetMaterialParameters(Sprite);
		const FNiagaraApiMaterialParameterDescriptor* Added = ListedAfterAdd.FindByPredicate([](const FNiagaraApiMaterialParameterDescriptor& Parameter) { return Parameter.Name == TEXT("Glow"); });
		TestTrue(TEXT("The listing reports it added"), Added != nullptr && Added->bAdded);
		TestTrue(TEXT("With its handle"), Added != nullptr && Added->Handle == Glow);

		TestTrue(TEXT("The add can be undone"), GEditor->UndoTransaction());
		TestTrue(TEXT("Undo removes the entry"), Sprite->MaterialParameters.Parameters.IsEmpty());
	});

	It("set_constant unbinds and sets in one undo step, and get_constant reads what the unbound binding would use", [this]()
	{
		if (!TestNotNull(TEXT("The sprite is added"), Sprite))
		{
			return;
		}

		const FNiagaraParameterBindingHandle Glow = Renderers()->AddMaterialParameter(Sprite, TEXT("Glow"));
		const FNiagaraApiVariableDescriptor Unbound = Bindings()->GetBinding(Glow);
		TestTrue(TEXT("An unbound binding reports no name and no type"), Unbound.Name.IsNone() && Unbound.Type.ClassStructOrEnum == nullptr);
		TestRaised(TEXT("Binding to a particle attribute"), [this, &Glow]() { Bindings()->SetBinding(Glow, Descriptor(FNiagaraTypeDefinition::GetFloatDef(), TEXT("Particles.Glow"))); }, TEXT("Particle Color node"));
		TestNotRaised(TEXT("Binding to a user parameter"), [this, &Glow]() { Bindings()->SetBinding(Glow, Descriptor(FNiagaraTypeDefinition::GetFloatDef(), TEXT("User.Glow"))); });
		TestTrue(TEXT("The parameter is bound"), IsBound(Glow));
		TestTrue(TEXT("A bound binding reports its parameter's type"), Bindings()->GetBinding(Glow).Type.ToDisplayString() == FNiagaraApiTypeDescriptor::FromTypeDefinition(FNiagaraTypeDefinition::GetFloatDef()).ToDisplayString());
		TestEqual(TEXT("A bound binding reports the constant unbinding leaves, the material's default"), Literals()->GetFloat(Bindings()->GetConstant(Glow)), 2.5f);

		const int32 QueueLength = Transactions->GetQueueLength();
		TestNotRaised(TEXT("Setting a float constant"), [this, &Glow]() { Bindings()->SetConstant(Glow, Literals()->MakeFloat(7.0f)); });
		TestFalse(TEXT("Setting a constant unbinds"), IsBound(Glow));
		TestEqual(TEXT("And the constant reads back"), Literals()->GetFloat(Bindings()->GetConstant(Glow)), 7.0f);
		TestEqual(TEXT("Both in one undo step"), Transactions->GetQueueLength(), QueueLength + 1);

		TestTrue(TEXT("The set can be undone"), GEditor->UndoTransaction());
		TestTrue(TEXT("Undo restores the binding"), Bindings()->GetBinding(Glow).Name == TEXT("User.Glow"));

		TestRaised(TEXT("A constant of another type"), [this, &Glow]() { Bindings()->SetConstant(Glow, Literals()->MakeInt(3)); }, TEXT("literals.make_float"));
		TestTrue(TEXT("Leaves the binding bound"), IsBound(Glow));
	});

	It("Vector, texture and static switch parameters take constants of their own types", [this]()
	{
		if (!TestNotNull(TEXT("The sprite is added"), Sprite))
		{
			return;
		}

		const FNiagaraParameterBindingHandle Tint = Renderers()->AddMaterialParameter(Sprite, TEXT("Tint"));
		TestTrue(TEXT("A vector starts with the material's color"), Literals()->GetColor(Bindings()->GetConstant(Tint)).Equals(FLinearColor(0.25f, 0.5f, 0.75f, 1.0f)));
		TestRaised(TEXT("A vector given a vector4"), [this, &Tint]() { Bindings()->SetConstant(Tint, Literals()->MakeVector4(FVector4(1.0, 0.0, 0.0, 1.0))); }, TEXT("literals.make_color"));
		TestNotRaised(TEXT("A vector given a color"), [this, &Tint]() { Bindings()->SetConstant(Tint, Literals()->MakeColor(FLinearColor::Red)); });
		TestTrue(TEXT("Which reads back"), Literals()->GetColor(Bindings()->GetConstant(Tint)).Equals(FLinearColor::Red));

		const FNiagaraParameterBindingHandle Mask = Renderers()->AddMaterialParameter(Sprite, TEXT("Mask"));
		const FNiagaraApiTypeDescriptor TextureType = FNiagaraApiTypeDescriptor::FromTypeDefinition(FNiagaraTypeDefinition::GetUTextureDef());
		const FNiagaraApiTypeDescriptor ObjectType = FNiagaraApiTypeDescriptor::FromTypeDefinition(FNiagaraTypeDefinition::GetUObjectDef());
		TestNotRaised(TEXT("A texture given a texture"), [this, &Mask, &TextureType]() { Bindings()->SetConstant(Mask, Literals()->MakeObject(TextureType, Texture.Get())); });
		TestTrue(TEXT("Which reads back"), Literals()->GetObject(Bindings()->GetConstant(Mask)) == Texture.Get());
		TestRaised(TEXT("A texture given a material"), [this, &Mask, &ObjectType]() { Bindings()->SetConstant(Mask, Literals()->MakeObject(ObjectType, Material.Get())); }, TEXT("is a Material"));
		TestTrue(TEXT("Keeps its texture"), Literals()->GetObject(Bindings()->GetConstant(Mask)) == Texture.Get());

		const FNiagaraParameterBindingHandle UseMask = Renderers()->AddMaterialParameter(Sprite, TEXT("UseMask"));
		TestTrue(TEXT("A static switch starts with the material's default"), Literals()->GetBool(Bindings()->GetConstant(UseMask)));
		TestNotRaised(TEXT("A static switch given a bool"), [this, &UseMask]() { Bindings()->SetConstant(UseMask, Literals()->MakeBool(false)); });
		TestFalse(TEXT("Which reads back"), ReadBool(TEXT("Reading the static switch"), UseMask));
	});

	It("clear_binding restores the material's default, remove_material_parameter drops the entry, and refusals raise", [this]()
	{
		if (!TestNotNull(TEXT("The sprite is added"), Sprite))
		{
			return;
		}

		const FNiagaraParameterBindingHandle Glow = Renderers()->AddMaterialParameter(Sprite, TEXT("Glow"));
		Bindings()->SetBinding(Glow, Descriptor(FNiagaraTypeDefinition::GetFloatDef(), TEXT("User.Glow")));
		TestTrue(TEXT("The parameter is bound"), IsBound(Glow));
		TestNotRaised(TEXT("Clearing a bound parameter"), [this, &Glow]() { Bindings()->ClearBinding(Glow); });
		TestFalse(TEXT("Unbinds it"), IsBound(Glow));
		TestEqual(TEXT("With the material's default"), Literals()->GetFloat(Bindings()->GetConstant(Glow)), 2.5f);

		TestNotRaised(TEXT("Removing the parameter"), [this]() { Renderers()->RemoveMaterialParameter(Sprite, TEXT("Glow")); });
		TestFalse(TEXT("Drops its binding"), Bindings()->GetBindings(Sprite).Contains(Glow));
		TestRaised(TEXT("Removing it again"), [this]() { Renderers()->RemoveMaterialParameter(Sprite, TEXT("Glow")); }, TEXT("has no entry for 'Glow'"));
		TestRaised(TEXT("Adding a name the materials lack"), [this]() { Renderers()->AddMaterialParameter(Sprite, TEXT("Missing")); }, TEXT("Available: Glow, Mask, Tint, UseMask"));

		UNiagaraRendererProperties* Light = Renderers()->AddRenderer(System.Get(), EmitterHandle, UNiagaraLightRendererProperties::StaticClass());
		if (TestNotNull(TEXT("The light is added"), Light))
		{
			TestRaised(TEXT("Listing a renderer without material parameters"), [this, Light]() { Renderers()->GetMaterialParameters(Light); }, TEXT("has no material parameters"));
		}
	});

	It("Binding an object parameter of a subclass of the type a binding takes says to declare it as that type", [this]()
	{
		if (!TestNotNull(TEXT("The sprite is added"), Sprite))
		{
			return;
		}
		const TArray<FNiagaraParameterBindingHandle> Handles = Bindings()->GetBindings(Sprite);
		const FNiagaraParameterBindingHandle* MaterialBinding = Handles.FindByPredicate([](const FNiagaraParameterBindingHandle& Handle) { return Handle.ToDisplayString().Contains(TEXT("MaterialUserParamBinding")); });
		if (!TestNotNull(TEXT("The sprite has a material user parameter binding"), MaterialBinding))
		{
			return;
		}
		const FNiagaraParameterBindingHandle Handle = *MaterialBinding;
		TestRaised(TEXT("Binding a Material parameter to a binding that takes MaterialInterface"), [this, &Handle]() { Bindings()->SetBinding(Handle, Descriptor(FNiagaraTypeDefinition(UMaterial::StaticClass()), TEXT("User.Mat"))); }, TEXT("takes a MaterialInterface parameter exactly, not a subclass such as Material"));
		TestEqual(TEXT("The refusal records no transaction"), Transactions->GetQueueLength(), 0);
	});

	It("Binding an int to a binding that takes an ID says how a stack makes one", [this]()
	{
		UNiagaraRendererProperties* Ribbon = Renderers()->AddRenderer(System.Get(), EmitterHandle, UNiagaraRibbonRendererProperties::StaticClass());
		if (!TestNotNull(TEXT("The ribbon is added"), Ribbon))
		{
			return;
		}
		const TArray<FNiagaraParameterBindingHandle> Handles = Bindings()->GetBindings(Ribbon);
		const FNiagaraParameterBindingHandle* IdBinding = Handles.FindByPredicate([](const FNiagaraParameterBindingHandle& Handle) { return Handle.ToDisplayString().Contains(TEXT("RibbonIdBinding")); });
		if (!TestNotNull(TEXT("The ribbon has an ID binding"), IdBinding))
		{
			return;
		}
		const FNiagaraParameterBindingHandle Handle = *IdBinding;
		const int32 QueueLength = Transactions->GetQueueLength();
		TestRaised(TEXT("Binding an int particle attribute"), [this, &Handle]() { Bindings()->SetBinding(Handle, Descriptor(FNiagaraTypeDefinition::GetIntDef(), TEXT("Particles.TrailIndex"))); }, TEXT("MakeNiagaraIDFromInt"));
		TestEqual(TEXT("The refusal records no transaction"), Transactions->GetQueueLength(), QueueLength);
	});

	It("The parameter bindings and literals areas are Python callable only, and every write can join a caller's transaction", [this]()
	{
		static const FName NAME_PythonCallable(TEXT("PythonCallable"));
		static const FName NAME_ShouldTransact(TEXT("bShouldTransact"));
		TestNotNull(TEXT("The subsystem holds the literals area"), Literals());
		for (const UClass* Area : { UNiagaraEditApiParameterBindings::StaticClass(), UNiagaraEditApiLiterals::StaticClass() })
		{
			for (TFieldIterator<UFunction> FunctionIt(Area, EFieldIteratorFlags::ExcludeSuper); FunctionIt; ++FunctionIt)
			{
				const UFunction* Function = *FunctionIt;
				TestTrue(FString::Printf(TEXT("%s is PythonCallable"), *Function->GetName()), Function->HasMetaData(NAME_PythonCallable));
				TestFalse(FString::Printf(TEXT("%s is not BlueprintCallable"), *Function->GetName()), Function->HasAnyFunctionFlags(FUNC_BlueprintCallable));
				if (!Function->HasAnyFunctionFlags(FUNC_Const))
				{
					TestNotNull(FString::Printf(TEXT("%s takes bShouldTransact"), *Function->GetName()), Function->FindPropertyByName(NAME_ShouldTransact));
				}
			}
		}
	});
}

#endif
