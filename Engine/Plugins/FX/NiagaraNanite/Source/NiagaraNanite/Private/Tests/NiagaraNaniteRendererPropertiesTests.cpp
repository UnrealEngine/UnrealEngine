// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Misc/AutomationTest.h"

#if WITH_DEV_AUTOMATION_TESTS && WITH_EDITORONLY_DATA

#include "NiagaraCommon.h"
#include "NiagaraConstants.h"
#include "NiagaraEmitter.h"
#include "NiagaraParameterComponentBinding.h"
#include "NiagaraRendererMaterialParameters.h"
#include "NiagaraTypes.h"
#include "Renderer/NiagaraNaniteRendererProperties.h"
#include "UObject/Package.h"
#include "UObject/StrongObjectPtr.h"

/**
 * Renaming or removing a parameter in the stack calls RenameVariable / RemoveVariable on every renderer of the emitter.
 * The Nanite renderer must update its attribute bindings, its per-instance component bindings and its material parameter
 * bindings; a binding that is skipped keeps the old name, so the user's binding is silently lost on the next compile.
 */
BEGIN_DEFINE_SPEC(FNiagaraNaniteRendererPropertiesSpec, "Niagara.Nanite.RendererProperties",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
	TStrongObjectPtr<UNiagaraEmitter> Emitter;
	TStrongObjectPtr<UNiagaraNaniteRendererProperties> Renderer;
	FVersionedNiagaraEmitterBase EmitterBase;

	static FNiagaraVariableBase Variable(const FNiagaraTypeDefinition& TypeDef, const TCHAR* Name)
	{
		return FNiagaraVariableBase(TypeDef, FName(Name));
	}

	/** Binds position, one per-instance component and two material parameters, one in the user and one in the emitter namespace. */
	bool BindFixture()
	{
		const FNiagaraTypeDefinition ColorDef = FNiagaraTypeDefinition::GetColorDef();
		Renderer->PositionBinding.SetValue(FName(TEXT("Particles.SourcePosition")), EmitterBase, Renderer->GetCurrentSourceMode());

		FNiagaraParameterBindingContext Context;
		Context.Owner = Renderer.Get();
		Context.Emitter = &EmitterBase;
		Context.SourceMode = Renderer->GetCurrentSourceMode();

		// Each parameter is bound as soon as it is added, because adding the next one can reallocate the array.
		const bool bUserTintBound = Renderer->MaterialParameters.FindOrAddParameter(FName(TEXT("UserTint")), ColorDef)
			.SetBoundParameter(Variable(ColorDef, TEXT("User.SourceTint")), Variable(ColorDef, TEXT("User.SourceTint")), Context);
		// Renames and removals only follow an emitter namespace binding that is resolved against this emitter.
		const bool bEmitterTintBound = Renderer->MaterialParameters.FindOrAddParameter(FName(TEXT("EmitterTint")), ColorDef)
			.SetBoundParameter(Variable(ColorDef, TEXT("Emitter.SourceTint")), Variable(ColorDef, TEXT("NaniteEmitter.SourceTint")), Context);

		FNiagaraFloatParameterComponentBinding& PerInstance = Renderer->PerInstanceDataBindings.AddDefaulted_GetRef();
		return
			TestEqual(TEXT("The position binding is set"), Renderer->PositionBinding.GetAliasedParameter().GetName().ToString(), FString(TEXT("Particles.SourcePosition"))) &&
			TestTrue(TEXT("The user tint material parameter is bound"), bUserTintBound) &&
			TestTrue(TEXT("The emitter tint material parameter is bound"), bEmitterTintBound) &&
			TestTrue(TEXT("The per-instance binding is set"),
				PerInstance.SetBoundParameter(Variable(ColorDef, TEXT("Particles.SourceColor.G")), Variable(ColorDef, TEXT("Particles.SourceColor.G")), Context));
	}

	/** The cases index the fixture's bindings directly, so a fixture that added a different number of entries must fail, not crash. */
	bool HasFixtureBindings()
	{
		return TestEqual(TEXT("The fixture has two material parameters"), Renderer->MaterialParameters.Parameters.Num(), 2)
			&& TestEqual(TEXT("The fixture has one per-instance binding"), Renderer->PerInstanceDataBindings.Num(), 1);
	}
END_DEFINE_SPEC(FNiagaraNaniteRendererPropertiesSpec)

void FNiagaraNaniteRendererPropertiesSpec::Define()
{
	BeforeEach([this]()
	{
		Emitter.Reset(NewObject<UNiagaraEmitter>(GetTransientPackage(), NAME_None, RF_Transient));
		Emitter->SetUniqueEmitterName(TEXT("NaniteEmitter"));
		EmitterBase = FVersionedNiagaraEmitterBase(Emitter.Get(), Emitter->GetExposedVersion().VersionGuid);
		Renderer.Reset(NewObject<UNiagaraNaniteRendererProperties>(Emitter.Get(), NAME_None, RF_Transient));
	});

	AfterEach([this]()
	{
		EmitterBase = FVersionedNiagaraEmitterBase();
		Renderer.Reset();
		if (Emitter.IsValid())
		{
			Emitter->MarkAsGarbage();
		}
		Emitter.Reset();
	});

	It("renames its attribute, per-instance and material parameter bindings and ignores other renames", [this]()
	{
		if (!BindFixture() || !HasFixtureBindings())
		{
			return;
		}
		const FNiagaraTypeDefinition ColorDef = FNiagaraTypeDefinition::GetColorDef();
		const FNiagaraTypeDefinition PositionDef = FNiagaraTypeDefinition::GetPositionDef();

		Renderer->RenameVariable(Variable(ColorDef, TEXT("Particles.Unrelated")), Variable(ColorDef, TEXT("Particles.Renamed")), EmitterBase);
		TestEqual(TEXT("An unrelated rename leaves the material parameter binding alone"), Renderer->MaterialParameters.Parameters[0].GetAliasedParameter().GetName().ToString(), FString(TEXT("User.SourceTint")));
		TestEqual(TEXT("An unrelated rename leaves the per-instance binding alone"), Renderer->PerInstanceDataBindings[0].GetAliasedParameter().GetName().ToString(), FString(TEXT("Particles.SourceColor.G")));

		Renderer->RenameVariable(Variable(PositionDef, TEXT("Particles.SourcePosition")), Variable(PositionDef, TEXT("Particles.MovedPosition")), EmitterBase);
		Renderer->RenameVariable(Variable(ColorDef, TEXT("Particles.SourceColor")), Variable(ColorDef, TEXT("Particles.MovedColor")), EmitterBase);
		Renderer->RenameVariable(Variable(ColorDef, TEXT("User.SourceTint")), Variable(ColorDef, TEXT("User.MovedTint")), EmitterBase);
		Renderer->RenameVariable(Variable(ColorDef, TEXT("Emitter.SourceTint")), Variable(ColorDef, TEXT("Emitter.MovedTint")), EmitterBase);

		TestEqual(TEXT("The position attribute binding follows the rename"), Renderer->PositionBinding.GetAliasedParameter().GetName().ToString(), FString(TEXT("Particles.MovedPosition")));

		const FNiagaraRendererMaterialParameter& UserTint = Renderer->MaterialParameters.Parameters[0];
		TestEqual(TEXT("The user material parameter binding follows the rename"), UserTint.GetAliasedParameter().GetName().ToString(), FString(TEXT("User.MovedTint")));
		TestEqual(TEXT("The user material parameter binding re-resolves"), UserTint.GetResolvedParameter().GetName().ToString(), FString(TEXT("User.MovedTint")));
		TestEqual(TEXT("The material parameter name is kept"), UserTint.MaterialParameterName, FName(TEXT("UserTint")));

		const FNiagaraRendererMaterialParameter& EmitterTint = Renderer->MaterialParameters.Parameters[1];
		TestEqual(TEXT("The emitter material parameter binding follows the rename"), EmitterTint.GetAliasedParameter().GetName().ToString(), FString(TEXT("Emitter.MovedTint")));
		TestEqual(TEXT("The emitter material parameter binding re-resolves against the emitter"), EmitterTint.GetResolvedParameter().GetName().ToString(), FString(TEXT("NaniteEmitter.MovedTint")));

		const FNiagaraFloatParameterComponentBinding& PerInstance = Renderer->PerInstanceDataBindings[0];
		TestEqual(TEXT("The per-instance binding follows the rename"), PerInstance.GetReferencedAliasedParameter().GetName().ToString(), FString(TEXT("Particles.MovedColor")));
		TestEqual(TEXT("The per-instance binding keeps its component suffix"), PerInstance.GetAliasedParameter().GetName().ToString(), FString(TEXT("Particles.MovedColor.G")));
		TestEqual(TEXT("The per-instance binding keeps its component"), PerInstance.Component, 1);
	});

	It("clears its attribute, per-instance and material parameter bindings when their parameters are removed", [this]()
	{
		if (!BindFixture() || !HasFixtureBindings())
		{
			return;
		}
		const FNiagaraTypeDefinition ColorDef = FNiagaraTypeDefinition::GetColorDef();
		const FNiagaraTypeDefinition PositionDef = FNiagaraTypeDefinition::GetPositionDef();
		const FNiagaraVariableBase DefaultPosition = GetDefault<UNiagaraNaniteRendererProperties>()->PositionBinding.GetAliasedParameter();

		Renderer->RemoveVariable(Variable(ColorDef, TEXT("Particles.Unrelated")), EmitterBase);
		TestTrue(TEXT("An unrelated removal leaves the material parameter binding alone"), Renderer->MaterialParameters.Parameters[0].GetAliasedParameter().IsValid());
		TestTrue(TEXT("An unrelated removal leaves the per-instance binding alone"), Renderer->PerInstanceDataBindings[0].GetAliasedParameter().IsValid());

		Renderer->RemoveVariable(Variable(PositionDef, TEXT("Particles.SourcePosition")), EmitterBase);
		Renderer->RemoveVariable(Variable(ColorDef, TEXT("Particles.SourceColor")), EmitterBase);
		Renderer->RemoveVariable(Variable(ColorDef, TEXT("User.SourceTint")), EmitterBase);
		Renderer->RemoveVariable(Variable(ColorDef, TEXT("Emitter.SourceTint")), EmitterBase);

		TestEqual(TEXT("The position attribute binding is back at its default"), Renderer->PositionBinding.GetAliasedParameter().GetName(), DefaultPosition.GetName());
		TestFalse(TEXT("The user material parameter binding is cleared"), Renderer->MaterialParameters.Parameters[0].GetAliasedParameter().IsValid());
		TestFalse(TEXT("The emitter material parameter binding is cleared"), Renderer->MaterialParameters.Parameters[1].GetAliasedParameter().IsValid());
		TestEqual(TEXT("The material parameter entries are kept"), Renderer->MaterialParameters.Parameters.Num(), 2);
		TestEqual(TEXT("The cleared material parameter keeps its name"), Renderer->MaterialParameters.Parameters[1].MaterialParameterName, FName(TEXT("EmitterTint")));
		TestFalse(TEXT("The per-instance binding is cleared"), Renderer->PerInstanceDataBindings[0].GetReferencedAliasedParameter().IsValid());
		TestFalse(TEXT("The per-instance displayed parameter is cleared"), Renderer->PerInstanceDataBindings[0].GetAliasedParameter().IsValid());
	});

	It("follows a rename and a removal of an emitter attribute binding in emitter source mode", [this]()
	{
		// In emitter source mode an attribute binding reads the emitter's data set, and an implicit binding keeps following the
		// renderer's source mode. A rename or removal that is applied in particle mode instead turns the binding into an explicit
		// emitter binding, or resets it to the particle default, so the renderer reads the wrong data set.
		const FNiagaraTypeDefinition PositionDef = FNiagaraTypeDefinition::GetPositionDef();
		Renderer->SourceMode = ENiagaraRendererSourceDataMode::Emitter;
		Renderer->UpdateSourceModeDerivates(Renderer->SourceMode, true);
		if (!TestEqual(TEXT("The renderer is in emitter source mode"), Renderer->GetCurrentSourceMode(), ENiagaraRendererSourceDataMode::Emitter))
		{
			return;
		}
		Renderer->PositionBinding.SetValue(FName(TEXT("Emitter.SourcePosition")), EmitterBase, Renderer->GetCurrentSourceMode());
		if (!TestEqual(TEXT("The bound position reads the emitter attribute SourcePosition"), Renderer->PositionBinding.GetDataSetBindableVariable().GetName(), FName(TEXT("SourcePosition")))
			|| !TestEqual(TEXT("The bound position follows the renderer's source mode"), Renderer->PositionBinding.GetBindingSourceMode(), ENiagaraBindingSource::ImplicitFromSource))
		{
			return;
		}

		Renderer->RenameVariable(Variable(PositionDef, TEXT("Emitter.SourcePosition")), Variable(PositionDef, TEXT("Emitter.MovedPosition")), EmitterBase);
		const FNiagaraVariableAttributeBinding& Renamed = Renderer->PositionBinding;
		TestEqual(TEXT("After the rename the position binding reads the renamed emitter attribute"), Renamed.GetDataSetBindableVariable().GetName(), FName(TEXT("MovedPosition")));
		TestEqual(TEXT("After the rename the position binding reads the emitter's own variable"), Renamed.GetParamMapBindableVariable().GetName(), FName(TEXT("NaniteEmitter.MovedPosition")));
		TestEqual(TEXT("After the rename the position binding still follows the renderer's source mode"), Renamed.GetBindingSourceMode(), ENiagaraBindingSource::ImplicitFromSource);
		TestFalse(TEXT("After the rename the position binding does not read particle data"), Renamed.IsParticleBinding());

		Renderer->RemoveVariable(Variable(PositionDef, TEXT("Emitter.MovedPosition")), EmitterBase);
		const FNiagaraVariableAttributeBinding& Removed = Renderer->PositionBinding;
		TestEqual(TEXT("After the removal the position binding reads the default Position attribute"), Removed.GetDataSetBindableVariable().GetName(), FName(TEXT("Position")));
		TestTrue(TEXT("After the removal the position binding reads the emitter namespace, not the particle namespace"),
			Removed.GetParamMapBindableVariable().IsInNameSpace(FNiagaraConstants::EmitterNamespaceString) || Removed.GetParamMapBindableVariable().IsInNameSpace(FStringView(TEXT("NaniteEmitter"))));
		TestEqual(TEXT("After the removal the position binding still follows the renderer's source mode"), Removed.GetBindingSourceMode(), ENiagaraBindingSource::ImplicitFromSource);
		TestFalse(TEXT("After the removal the position binding does not read particle data"), Removed.IsParticleBinding());
	});
}

#endif // WITH_DEV_AUTOMATION_TESTS && WITH_EDITORONLY_DATA
