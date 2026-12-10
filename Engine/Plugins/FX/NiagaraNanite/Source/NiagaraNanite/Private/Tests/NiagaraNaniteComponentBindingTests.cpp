// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Misc/AutomationTest.h"

#if WITH_DEV_AUTOMATION_TESTS && WITH_EDITORONLY_DATA

#include "NiagaraConstants.h"
#include "NiagaraEmitter.h"
#include "NiagaraParameterBindingInterface.h"
#include "NiagaraParameterComponentBinding.h"
#include "NiagaraTypes.h"
#include "StructUtils/StructView.h"
#include "UObject/Package.h"
#include "UObject/StrongObjectPtr.h"

/**
 * FNiagaraParameterComponentBinding feeds one float component of a vector parameter into the Nanite per-instance data.
 * The panel offers one candidate per component (Particles.Color.R, .G, ...); the binding stores the vector parameter and
 * the component index, and keeps the suffixed name for display. A wrong component index silently feeds the wrong channel,
 * and a binding that does not follow a rename or removal of its parameter loses or keeps a stale user binding.
 */
BEGIN_DEFINE_SPEC(FNiagaraNaniteComponentBindingSpec, "Niagara.Nanite.ComponentBinding",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
	TStrongObjectPtr<UNiagaraEmitter> Emitter;
	FVersionedNiagaraEmitterBase EmitterBase;

	static FNiagaraVariableBase Variable(const FNiagaraTypeDefinition& TypeDef, const TCHAR* Name)
	{
		return FNiagaraVariableBase(TypeDef, FName(Name));
	}

	FNiagaraParameterBindingContext MakeContext() const
	{
		FNiagaraParameterBindingContext Context;
		Context.Emitter = &EmitterBase;
		Context.SourceMode = ENiagaraRendererSourceDataMode::Particles;
		return Context;
	}

	static TArray<FString> CandidateNames(const TArray<FNiagaraVariableBase>& Candidates)
	{
		TArray<FString> Names;
		for (const FNiagaraVariableBase& Candidate : Candidates)
		{
			Names.Add(Candidate.GetName().ToString());
		}
		return Names;
	}
END_DEFINE_SPEC(FNiagaraNaniteComponentBindingSpec)

void FNiagaraNaniteComponentBindingSpec::Define()
{
	BeforeEach([this]()
	{
		Emitter.Reset(NewObject<UNiagaraEmitter>(GetTransientPackage(), NAME_None, RF_Transient));
		Emitter->SetUniqueEmitterName(TEXT("NaniteEmitter"));
		EmitterBase = FVersionedNiagaraEmitterBase(Emitter.Get(), Emitter->GetExposedVersion().VersionGuid);
	});

	AfterEach([this]()
	{
		EmitterBase = FVersionedNiagaraEmitterBase();
		if (Emitter.IsValid())
		{
			Emitter->MarkAsGarbage();
		}
		Emitter.Reset();
	});

	It("accepts only float, vector, quat, color and position parameters and no static variables", [this]()
	{
		const FNiagaraFloatParameterComponentBinding Binding;
		FNiagaraParameterBindingConstraints Constraints;
		Binding.GatherConstraints(MakeContext(), Constraints);

		const FNiagaraTypeDefinition Allowed[] =
		{
			FNiagaraTypeDefinition::GetFloatDef(), FNiagaraTypeDefinition::GetVec2Def(), FNiagaraTypeDefinition::GetVec3Def(), FNiagaraTypeDefinition::GetVec4Def(),
			FNiagaraTypeDefinition::GetQuatDef(), FNiagaraTypeDefinition::GetColorDef(), FNiagaraTypeDefinition::GetPositionDef(),
		};
		for (const FNiagaraTypeDefinition& TypeDef : Allowed)
		{
			TestTrue(*FString::Printf(TEXT("%s is accepted"), *TypeDef.GetName()), Constraints.IsTypeAllowed(TypeDef));
		}
		TestFalse(TEXT("An int is refused"), Constraints.IsTypeAllowed(FNiagaraTypeDefinition::GetIntDef()));
		TestFalse(TEXT("A bool is refused"), Constraints.IsTypeAllowed(FNiagaraTypeDefinition::GetBoolDef()));
		TestFalse(TEXT("Static variables are refused"), Constraints.AllowStaticVariables());
		TestFalse(TEXT("A static vector is refused"), Constraints.IsTypeAllowed(FNiagaraTypeDefinition::GetVec3Def().ToStaticDef()));
		TestTrue(TEXT("Particle parameters are accepted"), Constraints.AllowParticleParameters());
		TestTrue(TEXT("User parameters are accepted"), Constraints.AllowUserParameters());
	});

	It("expands a vector parameter into one candidate per component and leaves a float whole", [this]()
	{
		const FNiagaraFloatParameterComponentBinding Binding;
		const FNiagaraVariableBase Color = Variable(FNiagaraTypeDefinition::GetColorDef(), TEXT("Particles.Color"));
		TArray<FNiagaraVariableBase> Candidates;
		Binding.ExpandCandidate(Color, Candidates);
		TestEqual(TEXT("A color offers R, G, B and A"), CandidateNames(Candidates),
			TArray<FString>{ TEXT("Particles.Color.R"), TEXT("Particles.Color.G"), TEXT("Particles.Color.B"), TEXT("Particles.Color.A") });
		for (const FNiagaraVariableBase& Candidate : Candidates)
		{
			TestTrue(TEXT("Each color candidate keeps the color type"), Candidate.GetType() == FNiagaraTypeDefinition::GetColorDef());
		}

		Candidates.Reset();
		Binding.ExpandCandidate(Variable(FNiagaraTypeDefinition::GetPositionDef(), TEXT("Particles.Position")), Candidates);
		TestEqual(TEXT("A position offers X, Y and Z"), CandidateNames(Candidates),
			TArray<FString>{ TEXT("Particles.Position.X"), TEXT("Particles.Position.Y"), TEXT("Particles.Position.Z") });

		Candidates.Reset();
		Binding.ExpandCandidate(Variable(FNiagaraTypeDefinition::GetQuatDef(), TEXT("Particles.Rotation")), Candidates);
		TestEqual(TEXT("A quat offers X, Y, Z and W"), CandidateNames(Candidates),
			TArray<FString>{ TEXT("Particles.Rotation.X"), TEXT("Particles.Rotation.Y"), TEXT("Particles.Rotation.Z"), TEXT("Particles.Rotation.W") });

		Candidates.Reset();
		Binding.ExpandCandidate(Variable(FNiagaraTypeDefinition::GetVec2Def(), TEXT("User.UV")), Candidates);
		TestEqual(TEXT("A vector 2 offers X and Y"), CandidateNames(Candidates), TArray<FString>{ TEXT("User.UV.X"), TEXT("User.UV.Y") });

		Candidates.Reset();
		const FNiagaraVariableBase Scalar = Variable(FNiagaraTypeDefinition::GetFloatDef(), TEXT("Particles.Scalar"));
		Binding.ExpandCandidate(Scalar, Candidates);
		if (TestEqual(TEXT("A float offers a single candidate"), Candidates.Num(), 1))
		{
			TestTrue(TEXT("The float candidate is the parameter itself"), Candidates[0] == Scalar);
		}
	});

	It("splits a component candidate into the vector parameter and the component index", [this]()
	{
		const FNiagaraTypeDefinition ColorDef = FNiagaraTypeDefinition::GetColorDef();
		FNiagaraFloatParameterComponentBinding Binding;
		TestTrue(TEXT("Particles.Color.B is accepted"),
			Binding.SetBoundParameter(Variable(ColorDef, TEXT("Particles.Color.B")), Variable(ColorDef, TEXT("Particles.Color.B")), MakeContext()));
		TestEqual(TEXT("B is component 2"), Binding.Component, 2);
		TestTrue(TEXT("The aliased parameter is the color without its suffix"), Binding.GetReferencedAliasedParameter() == Variable(ColorDef, TEXT("Particles.Color")));
		TestTrue(TEXT("The resolved parameter is the color without its suffix"), Binding.GetResolvedParameter() == Variable(ColorDef, TEXT("Particles.Color")));
		TestTrue(TEXT("The displayed parameter keeps the suffix"), Binding.GetAliasedParameter() == Variable(ColorDef, TEXT("Particles.Color.B")));

		const FNiagaraTypeDefinition Vec3Def = FNiagaraTypeDefinition::GetVec3Def();
		TestTrue(TEXT("Emitter.Offset.X is accepted"),
			Binding.SetBoundParameter(Variable(Vec3Def, TEXT("Emitter.Offset.X")), Variable(Vec3Def, TEXT("NaniteEmitter.Offset.X")), MakeContext()));
		TestEqual(TEXT("X is component 0"), Binding.Component, 0);
		TestTrue(TEXT("The aliased parameter keeps the Emitter namespace"), Binding.GetReferencedAliasedParameter() == Variable(Vec3Def, TEXT("Emitter.Offset")));
		TestTrue(TEXT("The resolved parameter keeps the emitter name"), Binding.GetResolvedParameter() == Variable(Vec3Def, TEXT("NaniteEmitter.Offset")));

		const FNiagaraTypeDefinition FloatDef = FNiagaraTypeDefinition::GetFloatDef();
		TestTrue(TEXT("A float parameter is accepted whole"),
			Binding.SetBoundParameter(Variable(FloatDef, TEXT("Particles.Scalar")), Variable(FloatDef, TEXT("Particles.Scalar")), MakeContext()));
		TestEqual(TEXT("A float is component 0"), Binding.Component, 0);
		TestTrue(TEXT("A float keeps its full name"), Binding.GetReferencedAliasedParameter() == Variable(FloatDef, TEXT("Particles.Scalar")));
	});

	It("refuses mismatched, missing or unknown component suffixes and unsupported types without changing the binding", [this]()
	{
		const FNiagaraTypeDefinition ColorDef = FNiagaraTypeDefinition::GetColorDef();
		FNiagaraFloatParameterComponentBinding Binding;
		if (!TestTrue(TEXT("The initial binding is accepted"),
			Binding.SetBoundParameter(Variable(ColorDef, TEXT("Particles.Color.G")), Variable(ColorDef, TEXT("Particles.Color.G")), MakeContext())))
		{
			return;
		}

		TestFalse(TEXT("Aliased and resolved components that differ are refused"),
			Binding.SetBoundParameter(Variable(ColorDef, TEXT("Particles.Tint.R")), Variable(ColorDef, TEXT("Particles.Tint.A")), MakeContext()));
		TestFalse(TEXT("A vector parameter without a component suffix is refused"),
			Binding.SetBoundParameter(Variable(ColorDef, TEXT("Particles.Tint")), Variable(ColorDef, TEXT("Particles.Tint")), MakeContext()));
		TestFalse(TEXT("A suffix the type does not have is refused"),
			Binding.SetBoundParameter(Variable(ColorDef, TEXT("Particles.Tint.X")), Variable(ColorDef, TEXT("Particles.Tint.X")), MakeContext()));
		TestFalse(TEXT("An int parameter is refused"),
			Binding.SetBoundParameter(Variable(FNiagaraTypeDefinition::GetIntDef(), TEXT("Particles.Count")), Variable(FNiagaraTypeDefinition::GetIntDef(), TEXT("Particles.Count")), MakeContext()));

		TestEqual(TEXT("The component is unchanged after the refusals"), Binding.Component, 1);
		TestTrue(TEXT("The aliased parameter is unchanged after the refusals"), Binding.GetReferencedAliasedParameter() == Variable(ColorDef, TEXT("Particles.Color")));
		TestTrue(TEXT("The displayed parameter is unchanged after the refusals"), Binding.GetAliasedParameter() == Variable(ColorDef, TEXT("Particles.Color.G")));
	});

	It("follows a rename of its parameter and keeps the displayed component suffix", [this]()
	{
		const FNiagaraTypeDefinition ColorDef = FNiagaraTypeDefinition::GetColorDef();
		FNiagaraFloatParameterComponentBinding Binding;
		if (!TestTrue(TEXT("The binding is accepted"),
			Binding.SetBoundParameter(Variable(ColorDef, TEXT("Particles.Color.B")), Variable(ColorDef, TEXT("Particles.Color.B")), MakeContext())))
		{
			return;
		}

		TestFalse(TEXT("A rename of another parameter reports no change"),
			Binding.RenameParameter(Variable(ColorDef, TEXT("Particles.Other")), Variable(ColorDef, TEXT("Particles.Renamed")), MakeContext()));
		TestFalse(TEXT("A rename of a same-named parameter of another type reports no change"),
			Binding.RenameParameter(Variable(FNiagaraTypeDefinition::GetVec4Def(), TEXT("Particles.Color")), Variable(FNiagaraTypeDefinition::GetVec4Def(), TEXT("Particles.Renamed")), MakeContext()));
		TestTrue(TEXT("Unrelated renames leave the binding alone"), Binding.GetReferencedAliasedParameter() == Variable(ColorDef, TEXT("Particles.Color")));

		TestTrue(TEXT("The rename of the bound parameter reports a change"),
			Binding.RenameParameter(Variable(ColorDef, TEXT("Particles.Color")), Variable(ColorDef, TEXT("Particles.Tint")), MakeContext()));
		TestTrue(TEXT("The aliased parameter follows the rename"), Binding.GetReferencedAliasedParameter() == Variable(ColorDef, TEXT("Particles.Tint")));
		TestTrue(TEXT("The resolved parameter follows the rename"), Binding.GetResolvedParameter() == Variable(ColorDef, TEXT("Particles.Tint")));
		TestEqual(TEXT("The displayed parameter keeps its component suffix"), Binding.GetAliasedParameter().GetName().ToString(), FString(TEXT("Particles.Tint.B")));
		TestEqual(TEXT("The component index is kept"), Binding.Component, 2);
	});

	It("clears the binding when its parameter is removed and ignores other removals", [this]()
	{
		const FNiagaraTypeDefinition ColorDef = FNiagaraTypeDefinition::GetColorDef();
		FNiagaraFloatParameterComponentBinding Binding;
		if (!TestTrue(TEXT("The binding is accepted"),
			Binding.SetBoundParameter(Variable(ColorDef, TEXT("Particles.Color.A")), Variable(ColorDef, TEXT("Particles.Color.A")), MakeContext())))
		{
			return;
		}

		TestFalse(TEXT("Removing another parameter reports no change"), Binding.RemoveParameter(Variable(ColorDef, TEXT("Particles.Other")), nullptr, MakeContext()));
		TestFalse(TEXT("Removing a same-named parameter of another type reports no change"),
			Binding.RemoveParameter(Variable(FNiagaraTypeDefinition::GetVec4Def(), TEXT("Particles.Color")), nullptr, MakeContext()));
		TestTrue(TEXT("Unrelated removals leave the binding alone"), Binding.GetAliasedParameter() == Variable(ColorDef, TEXT("Particles.Color.A")));

		TestTrue(TEXT("Removing the bound parameter reports a change"), Binding.RemoveParameter(Variable(ColorDef, TEXT("Particles.Color")), nullptr, MakeContext()));
		TestFalse(TEXT("The aliased parameter is cleared"), Binding.GetReferencedAliasedParameter().IsValid());
		TestFalse(TEXT("The resolved parameter is cleared"), Binding.GetResolvedParameter().IsValid());
		TestFalse(TEXT("The displayed parameter is cleared"), Binding.GetAliasedParameter().IsValid());
		TestTrue(TEXT("The binding is back at its default"), Binding.IsBindingAtDefault(nullptr, MakeContext()));
	});

	It("follows rename and removal of an Emitter namespace parameter only from the emitter it resolves against", [this]()
	{
		const FNiagaraTypeDefinition Vec3Def = FNiagaraTypeDefinition::GetVec3Def();
		FNiagaraFloatParameterComponentBinding Binding;
		if (!TestTrue(TEXT("The binding is accepted"),
			Binding.SetBoundParameter(Variable(Vec3Def, TEXT("Emitter.Offset.Y")), Variable(Vec3Def, TEXT("NaniteEmitter.Offset.Y")), MakeContext())))
		{
			return;
		}

		TStrongObjectPtr<UNiagaraEmitter> OtherEmitter(NewObject<UNiagaraEmitter>(GetTransientPackage(), NAME_None, RF_Transient));
		OtherEmitter->SetUniqueEmitterName(TEXT("OtherEmitter"));
		const FVersionedNiagaraEmitterBase OtherBase(OtherEmitter.Get(), OtherEmitter->GetExposedVersion().VersionGuid);
		FNiagaraParameterBindingContext OtherContext = MakeContext();
		OtherContext.Emitter = &OtherBase;

		TestFalse(TEXT("Another emitter's rename reports no change"),
			Binding.RenameParameter(Variable(Vec3Def, TEXT("Emitter.Offset")), Variable(Vec3Def, TEXT("Emitter.Moved")), OtherContext));
		TestTrue(TEXT("Another emitter's rename leaves the aliased parameter alone"), Binding.GetReferencedAliasedParameter() == Variable(Vec3Def, TEXT("Emitter.Offset")));
		TestFalse(TEXT("Another emitter's removal reports no change"), Binding.RemoveParameter(Variable(Vec3Def, TEXT("Emitter.Offset")), nullptr, OtherContext));
		TestTrue(TEXT("Another emitter's removal leaves the binding set"), Binding.GetReferencedAliasedParameter() == Variable(Vec3Def, TEXT("Emitter.Offset")));

		TestTrue(TEXT("The owning emitter's rename reports a change"),
			Binding.RenameParameter(Variable(Vec3Def, TEXT("Emitter.Offset")), Variable(Vec3Def, TEXT("Emitter.Moved")), MakeContext()));
		TestTrue(TEXT("The aliased parameter follows the owning emitter's rename"), Binding.GetReferencedAliasedParameter() == Variable(Vec3Def, TEXT("Emitter.Moved")));
		TestTrue(TEXT("The resolved parameter carries the owning emitter's name"), Binding.GetResolvedParameter() == Variable(Vec3Def, TEXT("NaniteEmitter.Moved")));
		TestEqual(TEXT("The displayed parameter keeps its component suffix"), Binding.GetAliasedParameter().GetName().ToString(), FString(TEXT("Emitter.Moved.Y")));

		TestTrue(TEXT("The owning emitter's removal reports a change"), Binding.RemoveParameter(Variable(Vec3Def, TEXT("Emitter.Moved")), nullptr, MakeContext()));
		TestFalse(TEXT("The owning emitter's removal clears the binding"), Binding.GetReferencedAliasedParameter().IsValid());

		OtherEmitter->MarkAsGarbage();
	});

	It("re-resolves an Emitter namespace binding when the emitter is renamed", [this]()
	{
		const FNiagaraTypeDefinition Vec3Def = FNiagaraTypeDefinition::GetVec3Def();
		FNiagaraFloatParameterComponentBinding EmitterBinding;
		FNiagaraFloatParameterComponentBinding ParticleBinding;
		if (!TestTrue(TEXT("The emitter binding is accepted"),
				EmitterBinding.SetBoundParameter(Variable(Vec3Def, TEXT("Emitter.Offset.Z")), Variable(Vec3Def, TEXT("NaniteEmitter.Offset.Z")), MakeContext())) ||
			!TestTrue(TEXT("The particle binding is accepted"),
				ParticleBinding.SetBoundParameter(Variable(Vec3Def, TEXT("Particles.Offset.Z")), Variable(Vec3Def, TEXT("Particles.Offset.Z")), MakeContext())))
		{
			return;
		}

		if (!TestTrue(TEXT("The emitter is renamed"), Emitter->SetUniqueEmitterName(TEXT("RenamedEmitter"))))
		{
			return;
		}
		EmitterBinding.RenameEmitter(MakeContext());
		ParticleBinding.RenameEmitter(MakeContext());

		TestTrue(TEXT("The resolved parameter carries the new emitter name"), EmitterBinding.GetResolvedParameter() == Variable(Vec3Def, TEXT("RenamedEmitter.Offset")));
		TestTrue(TEXT("The aliased parameter keeps the Emitter namespace"), EmitterBinding.GetReferencedAliasedParameter() == Variable(Vec3Def, TEXT("Emitter.Offset")));
		TestEqual(TEXT("The displayed parameter is unchanged"), EmitterBinding.GetAliasedParameter().GetName().ToString(), FString(TEXT("Emitter.Offset.Z")));
		TestEqual(TEXT("The component index is unchanged"), EmitterBinding.Component, 2);
		TestTrue(TEXT("A particle binding is not touched by an emitter rename"), ParticleBinding.GetResolvedParameter() == Variable(Vec3Def, TEXT("Particles.Offset")));
	});

	It("reports and restores its default state including the constant value", [this]()
	{
		FNiagaraFloatParameterComponentBinding Binding;
		TestTrue(TEXT("A new binding is at its default"), Binding.IsBindingAtDefault(nullptr, MakeContext()));

		Binding.DefaultValue = 3.0f;
		TestFalse(TEXT("A changed constant value is not the default"), Binding.IsBindingAtDefault(nullptr, MakeContext()));
		Binding.DefaultValue = 0.0f;

		const FNiagaraTypeDefinition ColorDef = FNiagaraTypeDefinition::GetColorDef();
		if (!TestTrue(TEXT("The binding is accepted"),
			Binding.SetBoundParameter(Variable(ColorDef, TEXT("Particles.Color.R")), Variable(ColorDef, TEXT("Particles.Color.R")), MakeContext())))
		{
			return;
		}
		TestFalse(TEXT("A bound parameter is not the default"), Binding.IsBindingAtDefault(nullptr, MakeContext()));

		Binding.DefaultValue = 3.0f;
		TestTrue(TEXT("The reset succeeds"), Binding.ResetBindingToDefault(nullptr, MakeContext()));
		TestTrue(TEXT("The reset binding is at its default"), Binding.IsBindingAtDefault(nullptr, MakeContext()));
		TestFalse(TEXT("The reset clears the bound parameter"), Binding.GetReferencedAliasedParameter().IsValid());
		TestFalse(TEXT("The reset clears the displayed parameter"), Binding.GetAliasedParameter().IsValid());
		TestEqual(TEXT("The reset restores the constant value"), Binding.DefaultValue, 0.0f);
	});

	It("reads and writes the constant value only as a float", [this]()
	{
		FNiagaraFloatParameterComponentBinding Binding;
		Binding.DefaultValue = 1.5f;

		const FConstStructView Current = Binding.GetConstantValue();
		if (TestTrue(TEXT("The constant value is readable"), Current.IsValid()))
		{
			TestTrue(TEXT("The constant value is a Niagara float"), Current.GetScriptStruct() == FNiagaraTypeDefinition::GetFloatStruct());
			TestEqual(TEXT("The constant value reads the stored float"), Current.Get<const FNiagaraFloat>().Value, 1.5f);
		}

		FNiagaraFloat NewValue;
		NewValue.Value = 2.5f;
		TestTrue(TEXT("A float value is accepted"), Binding.SetConstantValue(FConstStructView::Make(NewValue)));
		TestEqual(TEXT("The accepted value is stored"), Binding.DefaultValue, 2.5f);

		FNiagaraInt32 IntValue;
		IntValue.Value = 7;
		TestFalse(TEXT("An int value of the same size is refused"), Binding.SetConstantValue(FConstStructView::Make(IntValue)));
		FNiagaraBool BoolValue;
		BoolValue.SetValue(true);
		TestFalse(TEXT("A bool value is refused"), Binding.SetConstantValue(FConstStructView::Make(BoolValue)));
		TestFalse(TEXT("An empty value is refused"), Binding.SetConstantValue(FConstStructView()));
		TestEqual(TEXT("Refused values leave the stored float alone"), Binding.DefaultValue, 2.5f);
	});
}

#endif // WITH_DEV_AUTOMATION_TESTS && WITH_EDITORONLY_DATA
