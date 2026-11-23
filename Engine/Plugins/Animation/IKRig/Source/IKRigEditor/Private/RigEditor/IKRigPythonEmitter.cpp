// Copyright Epic Games, Inc. All Rights Reserved.

#include "RigEditor/IKRigPythonEmitter.h"

#include "BoneContainer.h"
#include "Engine/SkeletalMesh.h"
#include "IKRigEditor.h"
#include "Kismet/KismetSystemLibrary.h"
#include "Misc/PackageName.h"
#include "RetargetEditor/IKRetargeterController.h"
#include "Retargeter/IKRetargeter.h"
#include "Retargeter/IKRetargetOps.h"
#include "Retargeter/RetargetOps/WeaponGoalsOp.h"
#include "Rig/IKRigDefinition.h"
#include "Rig/IKRigSkeleton.h"
#include "Rig/Solvers/IKRigSolverBase.h"
#include "RigEditor/IKRigController.h"
#include "StructUtils/InstancedStruct.h"
#include "StructUtils/PropertyBag.h"
#include "UObject/UnrealType.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(IKRigPythonEmitter)

namespace UE::IKRigEditor::PythonEmitterPrivate
{
	static const TCHAR* const UnsettableCommentPrefix = TEXT("# Not settable through the script API: ");

	// Two floating point values are equal for the comparisons when they differ by no more than FloatRelativeTolerance of the larger of the two,
	// or, for values near zero, by no more than FloatAbsoluteTolerance.
	static constexpr double FloatRelativeTolerance = 1.e-5;
	static constexpr double FloatAbsoluteTolerance = 1.e-8;

	static void RefuseScriptCall(const TCHAR* InFunctionName, const FString& InReason)
	{
		UE_LOGF(LogIKRigEditor, Warning, "%ls: %ls", InFunctionName, *InReason);
		UKismetSystemLibrary::RaiseScriptError(FString::Printf(TEXT("%s: %s"), InFunctionName, *InReason));
	}

	// False, after refusing the call, if InPackagePath and InAssetName do not name a valid package in a mounted content folder.
	static bool CheckDestination(const TCHAR* InFunctionName, const FString& InPackagePath, const FString& InAssetName)
	{
		const bool bValidName = !InAssetName.IsEmpty() && FName::IsValidXName(InAssetName, INVALID_OBJECTNAME_CHARACTERS INVALID_LONGPACKAGE_CHARACTERS);
		const FString PackageName = InPackagePath / InAssetName;
		if (!bValidName || InPackagePath.IsEmpty() || !FPackageName::IsValidLongPackageName(PackageName))
		{
			RefuseScriptCall(InFunctionName, FString::Printf(TEXT("The folder '%s' and the name '%s' do not make a valid package in a mounted content folder."), *InPackagePath, *InAssetName));
			return false;
		}
		return true;
	}

	// A Python string literal that holds InText. Every text the script takes from the assets (names, paths, settings text) goes into the script
	// through this, also in comments and in the messages the script raises, so no text can end a literal or a comment early.
	static FString ToPythonString(const FString& InText)
	{
		FString Result;
		Result.Reserve(InText.Len() + 2);
		Result += TEXT('\'');
		for (const TCHAR Character : InText)
		{
			switch (Character)
			{
			case TEXT('\\'): Result += TEXT("\\\\"); break;
			case TEXT('\''): Result += TEXT("\\'"); break;
			case TEXT('\n'): Result += TEXT("\\n"); break;
			case TEXT('\r'): Result += TEXT("\\r"); break;
			case TEXT('\t'): Result += TEXT("\\t"); break;
			default: Result += Character; break;
			}
		}
		Result += TEXT('\'');
		return Result;
	}

	static FString ToPythonString(const FName InName)
	{
		return ToPythonString(InName.ToString());
	}

	static const TCHAR* ToPythonBool(const bool bValue)
	{
		return bValue ? TEXT("True") : TEXT("False");
	}

	// 17 significant digits read back as the same double, and a float widened to a double reads back as the same float
	static FString ToPythonFloat(const double InValue)
	{
		return FString::Printf(TEXT("%.17g"), InValue);
	}

	// the Python name of a function: SetSourceRootBone is set_source_root_bone
	static FString ToPythonFunctionName(const FString& InFunctionName)
	{
		FString Result;
		for (int32 Index = 0; Index < InFunctionName.Len(); ++Index)
		{
			const TCHAR Character = InFunctionName[Index];
			if (Index > 0 && FChar::IsUpper(Character) && !FChar::IsUpper(InFunctionName[Index - 1]))
			{
				Result += TEXT('_');
			}
			Result += FChar::ToLower(Character);
		}
		return Result;
	}

	static const TCHAR* ToPythonSide(const ERetargetSourceOrTarget InSourceOrTarget)
	{
		return InSourceOrTarget == ERetargetSourceOrTarget::Source ? TEXT("unreal.RetargetSourceOrTarget.SOURCE") : TEXT("unreal.RetargetSourceOrTarget.TARGET");
	}

	static FString ToPythonAsset(const FSoftObjectPath& InPath)
	{
		return InPath.IsNull() ? FString(TEXT("None")) : FString::Printf(TEXT("unreal.load_object(None, %s)"), *ToPythonString(InPath.ToString()));
	}

	static FString ToPythonAsset(const UObject* InObject)
	{
		return InObject ? ToPythonAsset(FSoftObjectPath(InObject)) : FString(TEXT("None"));
	}

	// Struct text for import_text: the values nested in it are delimited (names and strings quoted and escaped), as ImportText reads them back.
	static FString ExportStructText(const UScriptStruct& InStruct, const void* InValue)
	{
		FString Text;
		InStruct.ExportText(Text, InValue, nullptr, nullptr, PPF_Delimited, nullptr);
		return Text;
	}

	// The text of a value; InPortFlags is PPF_Delimited for a value nested in struct text, PPF_None for one shown on its own.
	static FString ExportValueText(const FProperty& InProperty, const void* InValue, const EPropertyPortFlags InPortFlags = PPF_None)
	{
		FString Text;
		InProperty.ExportTextItem_Direct(Text, InValue, nullptr, nullptr, InPortFlags);
		return Text;
	}

	static FString ExportPreciseValueText(const FProperty& InProperty, const void* InValue);

	// The text form of a struct value, as UScriptStruct::ExportText makes it, but with every digit of its floating point values (ExportText keeps
	// six decimals, so a value read back from it can differ). A struct that exports itself, or has a fixed-size array, is exported as ExportText does.
	static FString ExportPreciseStructText(const UScriptStruct& InStruct, const void* InValue)
	{
		if (InStruct.StructFlags & STRUCT_ExportTextItemNative)
		{
			return ExportStructText(InStruct, InValue);
		}
		FString Text = TEXT("(");
		bool bFirst = true;
		for (TFieldIterator<FProperty> PropertyIt(&InStruct); PropertyIt; ++PropertyIt)
		{
			const FProperty* Property = *PropertyIt;
			if (!Property || !Property->ShouldPort(PPF_None))
			{
				continue;
			}
			if (Property->ArrayDim != 1)
			{
				return ExportStructText(InStruct, InValue);
			}
			Text += FString::Printf(TEXT("%s%s=%s"), bFirst ? TEXT("") : TEXT(","), *Property->GetName(), *ExportPreciseValueText(*Property, Property->ContainerPtrToValuePtr<void>(InValue)));
			bFirst = false;
		}
		Text += TEXT(")");
		return Text;
	}

	static FString ExportPreciseValueText(const FProperty& InProperty, const void* InValue)
	{
		if (const FFloatProperty* FloatProperty = CastField<FFloatProperty>(&InProperty))
		{
			return FString::Printf(TEXT("%.9g"), FloatProperty->GetPropertyValue(InValue));
		}
		if (const FDoubleProperty* DoubleProperty = CastField<FDoubleProperty>(&InProperty))
		{
			return FString::Printf(TEXT("%.17g"), DoubleProperty->GetPropertyValue(InValue));
		}
		if (const FStructProperty* StructProperty = CastField<FStructProperty>(&InProperty))
		{
			return ExportPreciseStructText(*StructProperty->Struct, InValue);
		}
		if (const FArrayProperty* ArrayProperty = CastField<FArrayProperty>(&InProperty))
		{
			FScriptArrayHelper Array(ArrayProperty, InValue);
			FString Text = TEXT("(");
			for (int32 Index = 0; Index < Array.Num(); ++Index)
			{
				Text += (Index > 0 ? TEXT(",") : TEXT("")) + ExportPreciseValueText(*ArrayProperty->Inner, Array.GetRawPtr(Index));
			}
			Text += TEXT(")");
			return Text;
		}
		return ExportValueText(InProperty, InValue, PPF_Delimited);
	}

	// A Python expression for the value of InProperty at InValue, to pass to set_editor_property on the object InOwnerExpression evaluates to.
	// Empty if the property's type has no Python form here.
	static FString PropertyValueToPython(const FProperty& InProperty, const void* InValue, const FString& InOwnerExpression)
	{
		const FString Getter = FString::Printf(TEXT("%s.get_editor_property(%s)"), *InOwnerExpression, *ToPythonString(InProperty.GetName()));
		if (const FBoolProperty* BoolProperty = CastField<FBoolProperty>(&InProperty))
		{
			return ToPythonBool(BoolProperty->GetPropertyValue(InValue));
		}
		if (const FEnumProperty* EnumProperty = CastField<FEnumProperty>(&InProperty))
		{
			const FNumericProperty* Underlying = EnumProperty->GetUnderlyingProperty();
			return Underlying ? FString::Printf(TEXT("type(%s).cast(%lld)"), *Getter, Underlying->GetSignedIntPropertyValue(InValue)) : FString();
		}
		if (const FByteProperty* ByteProperty = CastField<FByteProperty>(&InProperty); ByteProperty && ByteProperty->Enum)
		{
			return FString::Printf(TEXT("type(%s).cast(%d)"), *Getter, static_cast<int32>(ByteProperty->GetPropertyValue(InValue)));
		}
		if (const FNumericProperty* NumericProperty = CastField<FNumericProperty>(&InProperty))
		{
			if (NumericProperty->IsFloatingPoint())
			{
				return ToPythonFloat(NumericProperty->GetFloatingPointPropertyValue(InValue));
			}
			return FString::Printf(TEXT("%lld"), NumericProperty->GetSignedIntPropertyValue(InValue));
		}
		if (const FNameProperty* NameProperty = CastField<FNameProperty>(&InProperty))
		{
			return ToPythonString(NameProperty->GetPropertyValue(InValue));
		}
		if (const FStrProperty* StrProperty = CastField<FStrProperty>(&InProperty))
		{
			return ToPythonString(StrProperty->GetPropertyValue(InValue));
		}
		if (const FStructProperty* StructProperty = CastField<FStructProperty>(&InProperty))
		{
			return FString::Printf(TEXT("_import(%s, %s, %s)"), *Getter, *ToPythonString(ExportPreciseStructText(*StructProperty->Struct, InValue)), *ToPythonString(InProperty.GetName()));
		}
		if (const FSoftObjectProperty* SoftObjectProperty = CastField<FSoftObjectProperty>(&InProperty))
		{
			return ToPythonAsset(SoftObjectProperty->GetPropertyValue(InValue).ToSoftObjectPath());
		}
		if (const FObjectPropertyBase* ObjectProperty = CastField<FObjectPropertyBase>(&InProperty); ObjectProperty && !InProperty.HasAnyPropertyFlags(CPF_InstancedReference))
		{
			return ToPythonAsset(ObjectProperty->GetObjectPropertyValue(InValue));
		}
		return FString();
	}

	static bool HasFunction(const UObject* InObject, const TCHAR* InFunctionName)
	{
		return InObject && InObject->GetClass()->FindFunctionByName(InFunctionName) != nullptr;
	}

	// The function of the op controller InOpController that sets the bone reference InPropertyName of the op's settings from a bone name:
	// SetXBone for a bone reference X (SourceRoot is set by SetSourceRootBone), or SetX for one whose name ends in Bone (SourcePelvisBone is
	// set by SetSourcePelvisBone). Null if the controller has neither, taking one name.
	static const UFunction* FindBoneSetter(const UObject* InOpController, const FString& InPropertyName)
	{
		if (!InOpController)
		{
			return nullptr;
		}
		const FString Candidates[] = { TEXT("Set") + InPropertyName + TEXT("Bone"), InPropertyName.EndsWith(TEXT("Bone")) ? TEXT("Set") + InPropertyName : FString() };
		for (const FString& Candidate : Candidates)
		{
			const UFunction* Function = Candidate.IsEmpty() ? nullptr : InOpController->GetClass()->FindFunctionByName(*Candidate);
			if (Function && Function->NumParms == 1 && CastField<FNameProperty>(Function->PropertyLink) != nullptr)
			{
				return Function;
			}
		}
		return nullptr;
	}

	// an array of per-chain settings (structs with a TargetChainName), which the ops keep in the order of their IK Rig's chains
	static bool IsChainKeyedArray(const FArrayProperty& InProperty)
	{
		const FStructProperty* Inner = CastField<FStructProperty>(InProperty.Inner);
		return Inner && Inner->Struct && CastField<FNameProperty>(Inner->Struct->FindPropertyByName(TEXT("TargetChainName"))) != nullptr;
	}

	// data from older versions, converted when the asset loads (some old properties are only marked deprecated in their metadata)
	static bool IsDeprecatedProperty(const FProperty& InProperty)
	{
		return InProperty.HasAnyPropertyFlags(CPF_Deprecated) || InProperty.HasMetaData(TEXT("DeprecatedProperty"));
	}

	// The lines of a script, and the settings it cannot set (each also a comment in the script).
	struct FScript
	{
		TArray<FString> Lines;
		TArray<FString> Unsettable;

		void Add(const FString& InLine)
		{
			Lines.Add(InLine);
		}

		void AddUnsettable(const FString& InPath, const FString& InReason)
		{
			const FString Entry = FString::Printf(TEXT("%s: %s"), *InPath, *InReason);
			Unsettable.Add(Entry);
			Lines.Add(UnsettableCommentPrefix + Entry);
		}
	};

	static void AddHelpers(FScript& Script)
	{
		Script.Add(TEXT("import unreal"));
		Script.Add(TEXT(""));
		Script.Add(TEXT("def _import(value, text, what):"));
		Script.Add(TEXT("    if not value.import_text(text):"));
		Script.Add(TEXT("        raise RuntimeError('Could not import the text of ' + what)"));
		Script.Add(TEXT("    return value"));
		Script.Add(TEXT(""));
		Script.Add(TEXT("def _expect(result, expected, what):"));
		Script.Add(TEXT("    if result != expected:"));
		Script.Add(TEXT("        raise RuntimeError('%s returned %r instead of %r' % (what, result, expected))"));
		Script.Add(TEXT(""));
		Script.Add(TEXT("# a setter that refuses its settings does not stop the script: the script raises at the end, naming every refusal"));
		Script.Add(TEXT("_failures = []"));
		Script.Add(TEXT(""));
		Script.Add(TEXT("def _apply(what, function, *arguments):"));
		Script.Add(TEXT("    try:"));
		Script.Add(TEXT("        function(*arguments)"));
		Script.Add(TEXT("    except Exception as error:"));
		Script.Add(TEXT("        _failures.append('%s: %s' % (what, error))"));
		Script.Add(TEXT(""));
	}

	// The script refuses, before it creates anything, a destination that holds an asset already (loaded, or known to the asset registry): the IK
	// Rig factory would make the new asset under another name, and the asset tools would ask to replace the asset. It refuses again after
	// creating, if the new asset is not the one it named.
	static void AddCreate(FScript& Script, const FString& InPackagePath, const FString& InAssetName, const TCHAR* InVariable, const FString& InCreate)
	{
		const FString Destination = ToPythonString(InPackagePath / InAssetName);
		const FString Refusal = FString::Printf(TEXT("    raise RuntimeError('Could not create ' + %s + ': there is an asset of that name already')"), *Destination);
		Script.Add(FString::Printf(TEXT("if unreal.find_object(None, %s) is not None or len(unreal.AssetRegistryHelpers.get_asset_registry().get_assets_by_package_name(%s)) > 0:"), *Destination, *Destination));
		Script.Add(Refusal);
		Script.Add(FString::Printf(TEXT("%s = %s"), InVariable, *InCreate));
		Script.Add(FString::Printf(TEXT("if %s is None or %s.get_name() != %s:"), InVariable, InVariable, *ToPythonString(InAssetName)));
		Script.Add(Refusal);
	}

	static void AddFinish(FScript& Script)
	{
		Script.Add(TEXT(""));
		Script.Add(TEXT("if _failures:"));
		Script.Add(TEXT("    raise RuntimeError('These settings were not applied:\\n' + '\\n'.join(_failures))"));
	}

	// Sets the editable properties of InObject that InShouldSet accepts with set_editor_property, and names the others it accepts as unsettable.
	static void EmitObjectProperties(
		FScript& Script,
		const UObject& InObject,
		const FString& InObjectExpression,
		const FString& InPathPrefix,
		TFunctionRef<bool(const FProperty&)> InShouldSet)
	{
		for (TFieldIterator<FProperty> PropertyIt(InObject.GetClass()); PropertyIt; ++PropertyIt)
		{
			const FProperty* Property = *PropertyIt;
			if (!Property || Property->HasAnyPropertyFlags(CPF_Transient) || IsDeprecatedProperty(*Property) || !InShouldSet(*Property))
			{
				continue;
			}

			const bool bEditable = Property->HasAnyPropertyFlags(CPF_Edit) && !Property->HasAnyPropertyFlags(CPF_EditConst);
			const FString Value = bEditable ? PropertyValueToPython(*Property, Property->ContainerPtrToValuePtr<void>(&InObject), InObjectExpression) : FString();
			if (!Value.IsEmpty())
			{
				Script.Add(FString::Printf(TEXT("%s.set_editor_property(%s, %s)"), *InObjectExpression, *ToPythonString(Property->GetName()), *Value));
			}
			else
			{
				Script.AddUnsettable(InPathPrefix + Property->GetName(), bEditable
					? TEXT("the property's type has no Python value form that set_editor_property takes")
					: TEXT("the property is not editable, so set_editor_property cannot set it, and no controller function sets it"));
			}
		}
	}

	// The asset's own properties that differ from the class defaults and that no controller function in the script sets.
	static void EmitChangedAssetProperties(FScript& Script, const UObject& InAsset, const FString& InAssetExpression, TConstArrayView<FName> InSetByController)
	{
		const UObject* Defaults = InAsset.GetClass()->GetDefaultObject();
		EmitObjectProperties(Script, InAsset, InAssetExpression, FString(), [&InAsset, Defaults, InSetByController](const FProperty& InProperty)
		{
			return !InSetByController.Contains(InProperty.GetFName()) && Defaults && !InProperty.Identical_InContainer(&InAsset, Defaults);
		});
	}

	static FScript EmitIKRig(const UIKRigDefinition& InIKRig, const FString& InPackagePath, const FString& InAssetName)
	{
		FScript Script;
		AddHelpers(Script);
		AddCreate(Script, InPackagePath, InAssetName, TEXT("ik_rig"),
			FString::Printf(TEXT("unreal.IKRigDefinitionFactory.create_new_ik_rig_asset(%s, %s)"), *ToPythonString(InPackagePath), *ToPythonString(InAssetName)));
		Script.Add(TEXT("rig_controller = unreal.IKRigController.get_controller(ik_rig)"));
		Script.Add(TEXT(""));
		Script.Add(TEXT("def _connect_goal(goal_name, solver_index, connected):"));
		Script.Add(TEXT("    if rig_controller.is_goal_connected_to_solver(goal_name, solver_index) != connected:"));
		Script.Add(TEXT("        if connected:"));
		Script.Add(TEXT("            _expect(rig_controller.connect_goal_to_solver(goal_name, solver_index), True, 'connect_goal_to_solver ' + goal_name)"));
		Script.Add(TEXT("        else:"));
		Script.Add(TEXT("            _expect(rig_controller.disconnect_goal_from_solver(goal_name, solver_index), True, 'disconnect_goal_from_solver ' + goal_name)"));
		Script.Add(TEXT(""));

		UIKRigController* Controller = UIKRigController::GetController(&InIKRig);
		if (!Controller)
		{
			Script.AddUnsettable(TEXT("(asset)"), TEXT("the IK Rig has no controller"));
			return Script;
		}

		// the preview mesh, which also loads the hierarchy
		Script.Add(TEXT("# preview mesh and skeleton"));
		const USkeletalMesh* PreviewMesh = InIKRig.GetPreviewMesh();
		if (PreviewMesh)
		{
			Script.Add(FString::Printf(TEXT("_expect(rig_controller.set_skeletal_mesh(%s), True, 'set_skeletal_mesh')"), *ToPythonAsset(PreviewMesh)));
		}
		else if (!InIKRig.GetSkeleton().BoneNames.IsEmpty())
		{
			Script.AddUnsettable(TEXT("Skeleton"), TEXT("the hierarchy is loaded from the preview mesh, and the IK Rig has none"));
		}
		for (const FName ExcludedBone : InIKRig.GetSkeleton().ExcludedBones)
		{
			Script.Add(FString::Printf(TEXT("_expect(rig_controller.set_bone_excluded(%s, True), True, 'set_bone_excluded')"), *ToPythonString(ExcludedBone)));
		}

		// retarget root and root motion bone
		const FName RetargetRoot = Controller->GetRetargetRoot();
		if (!RetargetRoot.IsNone())
		{
			Script.Add(FString::Printf(TEXT("_expect(rig_controller.set_retarget_root(%s), True, 'set_retarget_root')"), *ToPythonString(RetargetRoot)));
		}
		const FName RootMotionBone = Controller->GetRootMotionBone();
		if (!RootMotionBone.IsNone())
		{
			Script.Add(FString::Printf(TEXT("_expect(rig_controller.set_root_motion_bone(%s), True, 'set_root_motion_bone')"), *ToPythonString(RootMotionBone)));
		}

		// the asset's other properties
		static const FName SetByController[] = { TEXT("PreviewSkeletalMesh"), TEXT("Skeleton"), TEXT("Goals"), TEXT("SolverStack"), TEXT("RetargetDefinition") };
		EmitChangedAssetProperties(Script, InIKRig, TEXT("ik_rig"), SetByController);

		// goals, with every editable goal setting (a new goal's current transform is its bone's, not the class default)
		const TArray<UIKRigEffectorGoal*>& Goals = InIKRig.GetGoalArray();
		const UIKRigEffectorGoal* GoalDefaults = GetDefault<UIKRigEffectorGoal>();
		for (int32 GoalIndex = 0; GoalIndex < Goals.Num(); ++GoalIndex)
		{
			const UIKRigEffectorGoal* Goal = Goals[GoalIndex];
			if (!Goal)
			{
				continue;
			}
			Script.Add(FString::Printf(TEXT("_expect(str(rig_controller.add_new_goal(%s, %s)), %s, 'add_new_goal')"), *ToPythonString(Goal->GoalName), *ToPythonString(Goal->BoneName), *ToPythonString(Goal->GoalName)));
		}

		// the goals' own settings are set at the end of the script (see EmitGoalSettings), after the solvers and chains that use the goals
		const auto EmitGoalSettings = [&Script, &Goals, GoalDefaults]()
		{
			for (int32 GoalIndex = 0; GoalIndex < Goals.Num(); ++GoalIndex)
			{
				const UIKRigEffectorGoal* Goal = Goals[GoalIndex];
				if (!Goal)
				{
					continue;
				}
				Script.Add(FString::Printf(TEXT("# goal %s"), *ToPythonString(Goal->GoalName)));
				Script.Add(FString::Printf(TEXT("goal = rig_controller.get_goal(%s)"), *ToPythonString(Goal->GoalName)));
				static const FName SetByAddNewGoal[] = { TEXT("GoalName"), TEXT("BoneName"), TEXT("InitialTransform") };
				EmitObjectProperties(Script, *Goal, TEXT("goal"), FString::Printf(TEXT("Goals[%d]."), GoalIndex), [Goal, GoalDefaults](const FProperty& InProperty)
				{
					const bool bEditable = InProperty.HasAnyPropertyFlags(CPF_Edit) && !InProperty.HasAnyPropertyFlags(CPF_EditConst);
					return !MakeArrayView(SetByAddNewGoal).Contains(InProperty.GetFName()) && (bEditable || !InProperty.Identical_InContainer(Goal, GoalDefaults));
				});
			}
		};

		// solvers
		const TArray<FIKRigSolverBase*> Solvers = Controller->GetSolverArray();
		for (int32 SolverIndex = 0; SolverIndex < Solvers.Num(); ++SolverIndex)
		{
			FIKRigSolverBase* Solver = Solvers[SolverIndex];
			if (!Solver)
			{
				continue;
			}
			const FString SolverPath = FString::Printf(TEXT("SolverStack[%d]"), SolverIndex);
			Script.Add(FString::Printf(TEXT("# solver %d"), SolverIndex));
			Script.Add(FString::Printf(TEXT("_expect(rig_controller.add_solver(%s), %d, 'add_solver')"), *ToPythonString(Controller->GetSolverType(SolverIndex)), SolverIndex));
			Script.Add(FString::Printf(TEXT("solver_controller = rig_controller.get_solver_controller(%d)"), SolverIndex));
			if (Solver->UsesStartBone() && !Solver->GetStartBone().IsNone())
			{
				Script.Add(FString::Printf(TEXT("_expect(rig_controller.set_start_bone(%s, %d), True, 'set_start_bone')"), *ToPythonString(Solver->GetStartBone()), SolverIndex));
			}
			if (Solver->UsesEndBone() && !Solver->GetEndBone().IsNone())
			{
				Script.Add(FString::Printf(TEXT("_expect(rig_controller.set_end_bone(%s, %d), True, 'set_end_bone')"), *ToPythonString(Solver->GetEndBone()), SolverIndex));
			}
			// a solver keeps its goals in the order they were connected: those with goal settings are connected in the solver's order, then the others
			TArray<FName> GoalOrder;
			if (Solver->UsesCustomGoalSettings())
			{
				TSet<FName> GoalsWithSettings;
				Solver->GetGoalsWithSettings(GoalsWithSettings);
				GoalOrder = GoalsWithSettings.Array();
			}
			for (const UIKRigEffectorGoal* Goal : Goals)
			{
				if (Goal)
				{
					GoalOrder.AddUnique(Goal->GoalName);
				}
			}
			for (const FName GoalName : GoalOrder)
			{
				Script.Add(FString::Printf(TEXT("_connect_goal(%s, %d, %s)"), *ToPythonString(GoalName), SolverIndex, ToPythonBool(Controller->IsGoalConnectedToSolver(GoalName, SolverIndex))));
			}

			UIKRigSolverControllerBase* SolverController = Controller->GetSolverController(SolverIndex);
			const UScriptStruct* SettingsType = Solver->GetSolverSettingsType();
			const FIKRigSolverSettingsBase* Settings = SettingsType ? Solver->GetSolverSettings() : nullptr;
			if (Settings && SettingsType)
			{
				if (HasFunction(SolverController, TEXT("GetSolverSettings")) && HasFunction(SolverController, TEXT("SetSolverSettings")))
				{
					Script.Add(FString::Printf(TEXT("_apply('the settings of solver %d', solver_controller.set_solver_settings, _import(solver_controller.get_solver_settings(), %s, 'the settings of solver %d'))"), SolverIndex,
						*ToPythonString(ExportPreciseStructText(*SettingsType, Settings)), SolverIndex));
				}
				else
				{
					Script.AddUnsettable(SolverPath + TEXT(".Settings"), TEXT("the solver's controller has no GetSolverSettings and SetSolverSettings functions"));
				}
			}

			if (Solver->UsesCustomGoalSettings())
			{
				TSet<FName> GoalsWithSettings;
				Solver->GetGoalsWithSettings(GoalsWithSettings);
				const UScriptStruct* GoalSettingsType = Solver->GetGoalSettingsType();
				const bool bHasGoalSettingsFunctions = HasFunction(SolverController, TEXT("GetGoalSettings")) && HasFunction(SolverController, TEXT("SetGoalSettings"));
				for (const FName GoalName : GoalsWithSettings)
				{
					const FIKRigGoalSettingsBase* GoalSettings = GoalSettingsType ? Solver->GetGoalSettings(GoalName) : nullptr;
					if (!GoalSettings || !GoalSettingsType)
					{
						continue;
					}
					if (bHasGoalSettingsFunctions)
					{
						const FString What = ToPythonString(FString::Printf(TEXT("the settings of goal %s in solver %d"), *GoalName.ToString(), SolverIndex));
						Script.Add(FString::Printf(TEXT("_apply(%s, solver_controller.set_goal_settings, %s, _import(solver_controller.get_goal_settings(%s), %s, %s))"), *What,
							*ToPythonString(GoalName), *ToPythonString(GoalName), *ToPythonString(ExportPreciseStructText(*GoalSettingsType, GoalSettings)), *What));
					}
					else
					{
						Script.AddUnsettable(FString::Printf(TEXT("%s.GoalSettings[%s]"), *SolverPath, *ToPythonString(GoalName)), TEXT("the solver's controller has no GetGoalSettings and SetGoalSettings functions"));
					}
				}
			}

			if (Solver->UsesCustomBoneSettings())
			{
				TSet<FName> BonesWithSettings;
				Solver->GetBonesWithSettings(BonesWithSettings);
				const UScriptStruct* BoneSettingsType = Solver->GetBoneSettingsType();
				const bool bHasBoneSettingsFunctions = HasFunction(SolverController, TEXT("GetBoneSettings")) && HasFunction(SolverController, TEXT("SetBoneSettings"));
				for (const FName BoneName : BonesWithSettings)
				{
					Script.Add(FString::Printf(TEXT("_expect(rig_controller.add_bone_setting(%s, %d), True, 'add_bone_setting')"), *ToPythonString(BoneName), SolverIndex));
					const FIKRigBoneSettingsBase* BoneSettings = BoneSettingsType ? Solver->GetBoneSettings(BoneName) : nullptr;
					if (!BoneSettings || !BoneSettingsType)
					{
						continue;
					}
					if (bHasBoneSettingsFunctions)
					{
						const FString What = ToPythonString(FString::Printf(TEXT("the settings of bone %s in solver %d"), *BoneName.ToString(), SolverIndex));
						Script.Add(FString::Printf(TEXT("_apply(%s, solver_controller.set_bone_settings, %s, _import(solver_controller.get_bone_settings(%s), %s, %s))"), *What,
							*ToPythonString(BoneName), *ToPythonString(BoneName), *ToPythonString(ExportPreciseStructText(*BoneSettingsType, BoneSettings)), *What));
					}
					else
					{
						Script.AddUnsettable(FString::Printf(TEXT("%s.BoneSettings[%s]"), *SolverPath, *ToPythonString(BoneName)), TEXT("the solver's controller has no GetBoneSettings and SetBoneSettings functions"));
					}
				}
			}

			if (!Controller->GetSolverEnabled(SolverIndex))
			{
				Script.Add(FString::Printf(TEXT("rig_controller.set_solver_enabled(%d, False)"), SolverIndex));
			}
		}

		// retarget chains
		Script.Add(TEXT("# retarget chains"));
		for (const FBoneChain& Chain : InIKRig.GetRetargetChains())
		{
			Script.Add(FString::Printf(TEXT("_expect(str(rig_controller.add_retarget_chain(%s, %s, %s, %s)), %s, 'add_retarget_chain')"),
				*ToPythonString(Chain.ChainName), *ToPythonString(Chain.StartBone.BoneName), *ToPythonString(Chain.EndBone.BoneName), *ToPythonString(Chain.IKGoalName), *ToPythonString(Chain.ChainName)));
		}

		EmitGoalSettings();
		AddFinish(Script);
		return Script;
	}

	static FScript EmitRetargeter(const UIKRetargeter& InRetargeter, const FString& InPackagePath, const FString& InAssetName)
	{
		FScript Script;
		AddHelpers(Script);
		AddCreate(Script, InPackagePath, InAssetName, TEXT("retargeter"),
			FString::Printf(TEXT("unreal.AssetToolsHelpers.get_asset_tools().create_asset(%s, %s, unreal.IKRetargeter, unreal.IKRetargetFactory())"),
				*ToPythonString(InAssetName), *ToPythonString(InPackagePath)));
		Script.Add(TEXT("retargeter_controller = unreal.IKRetargeterController.get_controller(retargeter)"));
		Script.Add(TEXT(""));
		Script.Add(TEXT("def _use_retarget_pose(pose_name, side):"));
		Script.Add(TEXT("    if pose_name not in [str(name) for name in retargeter_controller.get_retarget_poses(side).keys()]:"));
		Script.Add(TEXT("        _expect(str(retargeter_controller.create_retarget_pose(pose_name, side)), pose_name, 'create_retarget_pose')"));
		Script.Add(TEXT("    _expect(retargeter_controller.set_current_retarget_pose(pose_name, side), True, 'set_current_retarget_pose ' + pose_name)"));
		Script.Add(TEXT(""));
		Script.Add(TEXT("def _in_chain_order(requested, current, fields):"));
		Script.Add(TEXT("    for field in fields:"));
		Script.Add(TEXT("        order = [str(chain.get_editor_property('TargetChainName')) for chain in current.get_editor_property(field)]"));
		Script.Add(TEXT("        chains = list(requested.get_editor_property(field))"));
		Script.Add(TEXT("        chains.sort(key=lambda chain: order.index(str(chain.get_editor_property('TargetChainName'))) if str(chain.get_editor_property('TargetChainName')) in order else len(order))"));
		Script.Add(TEXT("        requested.set_editor_property(field, chains)"));
		Script.Add(TEXT("    return requested"));
		Script.Add(TEXT(""));

		UIKRetargeterController* Controller = UIKRetargeterController::GetController(&InRetargeter);
		if (!Controller)
		{
			Script.AddUnsettable(TEXT("(asset)"), TEXT("the IK Retargeter has no controller"));
			return Script;
		}

		// IK Rigs, and the preview meshes the retargeter stores (none: it shows its IK Rig's)
		Script.Add(TEXT("# IK Rigs and preview meshes"));
		for (const ERetargetSourceOrTarget Side : { ERetargetSourceOrTarget::Source, ERetargetSourceOrTarget::Target })
		{
			Script.Add(FString::Printf(TEXT("retargeter_controller.set_ik_rig(%s, %s)"), ToPythonSide(Side), *ToPythonAsset(InRetargeter.GetIKRig(Side))));
			const FName MeshPropertyName = Side == ERetargetSourceOrTarget::Source ? FName(TEXT("SourcePreviewMesh")) : FName(TEXT("TargetPreviewMesh"));
			if (const FSoftObjectProperty* MeshProperty = CastField<FSoftObjectProperty>(UIKRetargeter::StaticClass()->FindPropertyByName(MeshPropertyName)))
			{
				const FSoftObjectPath StoredMesh = MeshProperty->GetPropertyValue_InContainer(&InRetargeter).ToSoftObjectPath();
				Script.Add(FString::Printf(TEXT("retargeter_controller.set_preview_mesh(%s, %s)"), ToPythonSide(Side), *ToPythonAsset(StoredMesh)));
			}
		}

		// the asset's other properties
		static const FName SetByController[] =
		{
			TEXT("SourceIKRigAsset"), TEXT("TargetIKRigAsset"), TEXT("SourcePreviewMesh"), TEXT("TargetPreviewMesh"), TEXT("RetargetOps"), TEXT("Profiles"),
			TEXT("CurrentProfile"), TEXT("OverrideSets"), TEXT("Variables"), TEXT("SourceRetargetPoses"), TEXT("TargetRetargetPoses"),
			TEXT("CurrentSourceRetargetPose"), TEXT("CurrentTargetRetargetPose"),
		};
		EmitChangedAssetProperties(Script, InRetargeter, TEXT("retargeter"), SetByController);

		// retarget poses, then the current ones
		for (const ERetargetSourceOrTarget Side : { ERetargetSourceOrTarget::Source, ERetargetSourceOrTarget::Target })
		{
			Script.Add(FString::Printf(TEXT("# %s retarget poses"), Side == ERetargetSourceOrTarget::Source ? TEXT("source") : TEXT("target")));
			for (const TPair<FName, FIKRetargetPose>& Pose : Controller->GetRetargetPoses(Side))
			{
				Script.Add(FString::Printf(TEXT("_use_retarget_pose(%s, %s)"), *ToPythonString(Pose.Key), ToPythonSide(Side)));
				// vectors and quaternions are read from text: the constructors of unreal.Vector and unreal.Quat can take the values in single precision
				const FVector RootOffset = Pose.Value.GetRootTranslationDelta();
				const FString RootOffsetText = FString::Printf(TEXT("(X=%s,Y=%s,Z=%s)"), *ToPythonFloat(RootOffset.X), *ToPythonFloat(RootOffset.Y), *ToPythonFloat(RootOffset.Z));
				Script.Add(FString::Printf(TEXT("retargeter_controller.set_root_offset_in_retarget_pose(_import(unreal.Vector(), %s, 'a root offset'), %s)"),
					*ToPythonString(RootOffsetText), ToPythonSide(Side)));
				for (const TPair<FName, FQuat>& BoneOffset : Pose.Value.GetAllDeltaRotations())
				{
					const FQuat& Rotation = BoneOffset.Value;
					const FString RotationText = FString::Printf(TEXT("(X=%s,Y=%s,Z=%s,W=%s)"), *ToPythonFloat(Rotation.X), *ToPythonFloat(Rotation.Y), *ToPythonFloat(Rotation.Z), *ToPythonFloat(Rotation.W));
					Script.Add(FString::Printf(TEXT("retargeter_controller.set_rotation_offset_for_retarget_pose_bone(%s, _import(unreal.Quat(), %s, 'a bone rotation offset'), %s)"),
						*ToPythonString(BoneOffset.Key), *ToPythonString(RotationText), ToPythonSide(Side)));
				}
			}
			Script.Add(FString::Printf(TEXT("_use_retarget_pose(%s, %s)"), *ToPythonString(Controller->GetCurrentRetargetPoseName(Side)), ToPythonSide(Side)));
		}

		// the op stack: ops without a parent first, then their children (an op needs its parent in the stack), then each op is moved to its place
		Script.Add(TEXT("# op stack"));
		Script.Add(TEXT("retargeter_controller.remove_all_ops()"));
		Script.Add(TEXT("def _op_index(op_name):"));
		Script.Add(TEXT("    index = retargeter_controller.get_index_of_op_by_name(op_name)"));
		Script.Add(TEXT("    if index < 0:"));
		Script.Add(TEXT("        raise RuntimeError('There is no op named ' + op_name)"));
		Script.Add(TEXT("    return index"));
		Script.Add(TEXT(""));
		Script.Add(TEXT("def _move_op(op_name, index):"));
		Script.Add(TEXT("    current = _op_index(op_name)"));
		Script.Add(TEXT("    if current != index and not retargeter_controller.move_retarget_op_in_stack(current, index):"));
		Script.Add(TEXT("        _failures.append('op %s: could not move it from position %d to position %d' % (op_name, current, index))"));
		Script.Add(TEXT(""));
		const TArray<FInstancedStruct>& OpStructs = InRetargeter.GetRetargetOps();
		TArray<int32> AddOrder;
		for (const bool bWithParent : { false, true })
		{
			for (int32 OpIndex = 0; OpIndex < OpStructs.Num(); ++OpIndex)
			{
				const FIKRetargetOpBase* Op = Controller->GetRetargetOpByIndex(OpIndex);
				if (Op && OpStructs[OpIndex].GetScriptStruct() && Op->GetParentOpName().IsNone() != bWithParent)
				{
					AddOrder.Add(OpIndex);
				}
			}
		}
		for (const int32 OpIndex : AddOrder)
		{
			const FIKRetargetOpBase* Op = Controller->GetRetargetOpByIndex(OpIndex);
			const UScriptStruct* OpType = OpStructs[OpIndex].GetScriptStruct();
			if (!Op || !OpType)
			{
				continue;
			}
			const FString OpName = ToPythonString(Op->GetName());
			Script.Add(FString::Printf(TEXT("_expect(str(retargeter_controller.set_op_name(%s, retargeter_controller.add_retarget_op(%s))), %s, %s)"),
				*OpName, *ToPythonString(OpType->GetPathName()), *OpName, *ToPythonString(TEXT("add_retarget_op ") + OpType->GetName())));
			if (!Op->GetParentOpName().IsNone())
			{
				const FString ParentName = ToPythonString(Op->GetParentOpName());
				Script.Add(FString::Printf(TEXT("if str(retargeter_controller.get_parent_op_by_name(%s)) != %s:"), *OpName, *ParentName));
				Script.Add(FString::Printf(TEXT("    _expect(retargeter_controller.set_parent_op_by_name(%s, %s), True, 'set_parent_op_by_name')"), *OpName, *ParentName));
			}
		}
		for (int32 OpIndex = 0; OpIndex < OpStructs.Num(); ++OpIndex)
		{
			if (const FIKRetargetOpBase* Op = Controller->GetRetargetOpByIndex(OpIndex))
			{
				Script.Add(FString::Printf(TEXT("_move_op(%s, %d)"), *ToPythonString(Op->GetName()), OpIndex));
			}
		}

		// each op's IK Rig, the bones it only sets through its controller's own functions, and its settings. In the order the ops were added,
		// parents first: assigning an op's IK Rig regenerates its children's per-chain settings, and the stack keeps children before their parents.
		for (const int32 OpIndex : AddOrder)
		{
			FIKRetargetOpBase* Op = Controller->GetRetargetOpByIndex(OpIndex);
			if (!Op)
			{
				continue;
			}
			const FString OpPath = FString::Printf(TEXT("RetargetOps[%d]"), OpIndex);
			const FString OpName = Op->GetName().ToString();
			Script.Add(FString::Printf(TEXT("# op %d: %s"), OpIndex, *ToPythonString(OpName)));
			Script.Add(FString::Printf(TEXT("op_controller = retargeter_controller.get_op_controller(_op_index(%s))"), *ToPythonString(OpName)));

			UIKRetargetOpControllerBase* OpController = Controller->GetOpController(OpIndex);
			if (HasFunction(OpController, TEXT("SetIKRig")))
			{
				Script.Add(FString::Printf(TEXT("op_controller.set_ik_rig(%s)"), *ToPythonAsset(Op->GetCustomTargetIKRig())));
			}
			const UScriptStruct* SettingsType = Op->GetSettingsType();
			const FIKRetargetOpSettingsBase* Settings = SettingsType ? Op->GetSettings() : nullptr;
			if (!Settings || !SettingsType)
			{
				continue;
			}
			// a bone the op's settings hold in a bone reference that the controller sets with its own function (see FindBoneSetter)
			for (TFieldIterator<FStructProperty> PropertyIt(SettingsType); PropertyIt; ++PropertyIt)
			{
				const FStructProperty* BoneProperty = *PropertyIt;
				const UFunction* Setter = BoneProperty && BoneProperty->Struct == FBoneReference::StaticStruct() ? FindBoneSetter(OpController, BoneProperty->GetName()) : nullptr;
				if (BoneProperty && Setter)
				{
					const FBoneReference* Bone = BoneProperty->ContainerPtrToValuePtr<FBoneReference>(Settings);
					Script.Add(FString::Printf(TEXT("_apply(%s, op_controller.%s, %s)"), *ToPythonString(FString::Printf(TEXT("the %s of op %s"), *BoneProperty->GetName(), *OpName)),
						*ToPythonFunctionName(Setter->GetName()), *ToPythonString(Bone ? Bone->BoneName : NAME_None)));
				}
			}
			// the bones of the Weapon Goals op, which its controller sets with SetBone, naming each by its weapon bone
			if (UIKRetargetWeaponGoalsOpController* WeaponController = Cast<UIKRetargetWeaponGoalsOpController>(OpController))
			{
				for (int32 WeaponBone = 0; WeaponBone < static_cast<int32>(ERetargetWeaponBone::Count); ++WeaponBone)
				{
					Script.Add(FString::Printf(TEXT("_apply(%s, op_controller.set_bone, unreal.RetargetWeaponBone.cast(%d), %s)"),
						*ToPythonString(FString::Printf(TEXT("weapon bone %d of op %s"), WeaponBone, *OpName)), WeaponBone,
						*ToPythonString(WeaponController->GetBone(static_cast<ERetargetWeaponBone>(WeaponBone)))));
				}
			}
			// the bones of the Filter Bone op, which its controller adds with AddBoneToFilter
			const FArrayProperty* FilterProperty = CastField<FArrayProperty>(SettingsType->FindPropertyByName(TEXT("BonesToFilter")));
			const FStructProperty* FilterEntryProperty = FilterProperty ? CastField<FStructProperty>(FilterProperty->Inner) : nullptr;
			const FStructProperty* FilteredBoneProperty = FilterEntryProperty ? CastField<FStructProperty>(FilterEntryProperty->Struct->FindPropertyByName(TEXT("TargetBone"))) : nullptr;
			if (FilterProperty && FilteredBoneProperty && FilteredBoneProperty->Struct == FBoneReference::StaticStruct() && HasFunction(OpController, TEXT("AddBoneToFilter")))
			{
				FScriptArrayHelper Entries(FilterProperty, FilterProperty->ContainerPtrToValuePtr<void>(Settings));
				for (int32 EntryIndex = 0; EntryIndex < Entries.Num(); ++EntryIndex)
				{
					const FBoneReference* FilteredBone = FilteredBoneProperty->ContainerPtrToValuePtr<FBoneReference>(Entries.GetRawPtr(EntryIndex));
					Script.Add(FString::Printf(TEXT("_apply(%s, op_controller.add_bone_to_filter, %s)"),
						*ToPythonString(FString::Printf(TEXT("bone to filter %d of op %s"), EntryIndex, *OpName)), *ToPythonString(FilteredBone ? FilteredBone->BoneName : NAME_None)));
				}
			}
			// the bone pairs of the Pin Bones op, which its controller sets with SetBonePair
			const FArrayProperty* PairsProperty = CastField<FArrayProperty>(SettingsType->FindPropertyByName(TEXT("BonesToPin")));
			const FStructProperty* PairProperty = PairsProperty ? CastField<FStructProperty>(PairsProperty->Inner) : nullptr;
			const FStructProperty* FromProperty = PairProperty ? CastField<FStructProperty>(PairProperty->Struct->FindPropertyByName(TEXT("BoneToCopyFrom"))) : nullptr;
			const FStructProperty* ToProperty = PairProperty ? CastField<FStructProperty>(PairProperty->Struct->FindPropertyByName(TEXT("BoneToCopyTo"))) : nullptr;
			if (PairsProperty && FromProperty && ToProperty && FromProperty->Struct == FBoneReference::StaticStruct() && ToProperty->Struct == FBoneReference::StaticStruct()
				&& HasFunction(OpController, TEXT("SetBonePair")))
			{
				FScriptArrayHelper Pairs(PairsProperty, PairsProperty->ContainerPtrToValuePtr<void>(Settings));
				for (int32 PairIndex = 0; PairIndex < Pairs.Num(); ++PairIndex)
				{
					const FBoneReference* From = FromProperty->ContainerPtrToValuePtr<FBoneReference>(Pairs.GetRawPtr(PairIndex));
					const FBoneReference* To = ToProperty->ContainerPtrToValuePtr<FBoneReference>(Pairs.GetRawPtr(PairIndex));
					Script.Add(FString::Printf(TEXT("_apply(%s, op_controller.set_bone_pair, %s, %s)"), *ToPythonString(FString::Printf(TEXT("bone pair %d of op %s"), PairIndex, *OpName)),
						*ToPythonString(From ? From->BoneName : NAME_None), *ToPythonString(To ? To->BoneName : NAME_None)));
				}
			}
			if (HasFunction(OpController, TEXT("GetSettings")) && HasFunction(OpController, TEXT("SetSettings")))
			{
				// the per-chain settings are given in the op's own chain order, which follows its IK Rig and is not a setting
				TArray<FString> ChainArrays;
				for (TFieldIterator<FArrayProperty> PropertyIt(SettingsType); PropertyIt; ++PropertyIt)
				{
					if (*PropertyIt && IsChainKeyedArray(**PropertyIt))
					{
						ChainArrays.Add(ToPythonString(PropertyIt->GetName()));
					}
				}
				const FString What = ToPythonString(FString::Printf(TEXT("the settings of op %s"), *OpName));
				const FString Requested = FString::Printf(TEXT("_import(op_controller.get_settings(), %s, %s)"), *ToPythonString(ExportPreciseStructText(*SettingsType, Settings)), *What);
				Script.Add(FString::Printf(TEXT("_apply(%s, op_controller.set_settings, %s)"), *What, ChainArrays.IsEmpty()
					? *Requested
					: *FString::Printf(TEXT("_in_chain_order(%s, op_controller.get_settings(), [%s])"), *Requested, *FString::Join(ChainArrays, TEXT(", ")))));
			}
			else
			{
				Script.AddUnsettable(OpPath + TEXT(".Settings"), TEXT("the op's controller has no GetSettings and SetSettings functions"));
			}
		}

		// the chain mapping of each op that has one
		for (const FName OpName : Controller->GetOpsWithChainMaps())
		{
			for (const TPair<FName, FName>& Mapping : Controller->GetChainMap(OpName))
			{
				Script.Add(FString::Printf(TEXT("_expect(retargeter_controller.set_source_chain(%s, %s, %s), True, 'set_source_chain')"),
					*ToPythonString(Mapping.Value), *ToPythonString(Mapping.Key), *ToPythonString(OpName)));
			}
		}

		// variables
		// variables. No script function makes a variable that holds a container (an array, set or map): the script makes it with the type of
		// its values, and names its container type and value as unsettable.
		Script.Add(TEXT("# variables"));
		const FStructProperty* VariablesProperty = CastField<FStructProperty>(UIKRetargeter::StaticClass()->FindPropertyByName(TEXT("Variables")));
		const FRetargetVariableContainer* Variables = VariablesProperty ? VariablesProperty->ContainerPtrToValuePtr<FRetargetVariableContainer>(&InRetargeter) : nullptr;
		for (const FName Variable : Controller->GetVariableNames())
		{
			const FString VariableName = ToPythonString(Variable);
			Script.Add(FString::Printf(TEXT("_expect(str(retargeter_controller.add_new_variable(%s)), %s, 'add_new_variable')"), *VariableName, *VariableName));
			Script.Add(FString::Printf(TEXT("_expect(retargeter_controller.set_variable_value_type(%s, type(retargeter_controller.get_variable_value_type(%s)).cast(%d), %s), True, 'set_variable_value_type')"),
				*VariableName, *VariableName, static_cast<int32>(Controller->GetVariableValueType(Variable)), *ToPythonAsset(Controller->GetVariableValueTypeObject(Variable))));
			const FPropertyBagPropertyDesc* Desc = Variables ? Variables->Bag.FindPropertyDescByName(Variable) : nullptr;
			if (Desc && !Desc->ContainerTypes.IsEmpty())
			{
				Script.AddUnsettable(FString::Printf(TEXT("Variables[%s]"), *VariableName),
					TEXT("the variable holds a container of values, and no script function sets a variable's container type, so the script makes it hold one value and does not set its default value"));
				continue;
			}
			Script.Add(FString::Printf(TEXT("_expect(retargeter_controller.set_variable_default_value(%s, %s), True, 'set_variable_default_value')"),
				*VariableName, *ToPythonString(Controller->GetVariableDefaultValue(Variable))));
		}

		// override sets, each made and given its parent before the next, a parent before its children and otherwise in display order. The
		// controller gives a new set the next display order after the root-level sets (counting the new set itself at 0) and keeps it when the set
		// is given a parent, so the display orders the script makes are worked out here, and one it cannot make is named as unsettable.
		Script.Add(TEXT("# override sets"));
		const TMap<FName, FRetargetOverrideSet>& OverrideSetMap = InRetargeter.GetOverrideSets();
		TArray<FName> PendingSets = Controller->GetOverrideSetNames();
		TArray<FName> OverrideSets;
		TMap<FName, TPair<FName, int32>> MadeSets;
		while (!PendingSets.IsEmpty())
		{
			int32 NextIndex = INDEX_NONE;
			for (int32 Index = 0; Index < PendingSets.Num(); ++Index)
			{
				const FRetargetOverrideSet* Candidate = OverrideSetMap.Find(PendingSets[Index]);
				const FRetargetOverrideSet* Best = NextIndex == INDEX_NONE ? nullptr : OverrideSetMap.Find(PendingSets[NextIndex]);
				const bool bReady = !Candidate || Candidate->ParentName.IsNone() || MadeSets.Contains(Candidate->ParentName);
				if (bReady && (NextIndex == INDEX_NONE || (Candidate && Best && Candidate->DisplayOrder < Best->DisplayOrder)))
				{
					NextIndex = Index;
				}
			}
			const FName SetName = PendingSets[NextIndex == INDEX_NONE ? 0 : NextIndex];
			PendingSets.RemoveAt(NextIndex == INDEX_NONE ? 0 : NextIndex);
			OverrideSets.Add(SetName);

			int32 HighestRootOrder = 0;
			for (const TPair<FName, TPair<FName, int32>>& Made : MadeSets)
			{
				HighestRootOrder = Made.Value.Key.IsNone() ? FMath::Max(HighestRootOrder, Made.Value.Value) : HighestRootOrder;
			}
			const FRetargetOverrideSet* Set = OverrideSetMap.Find(SetName);
			const FName ParentSet = Set ? Set->ParentName : NAME_None;
			MadeSets.Add(SetName, TPair<FName, int32>(ParentSet, HighestRootOrder + 1));

			const FString SetLiteral = ToPythonString(SetName);
			Script.Add(FString::Printf(TEXT("_expect(str(retargeter_controller.add_new_retarget_override_set(%s)), %s, 'add_new_retarget_override_set')"), *SetLiteral, *SetLiteral));
			if (!ParentSet.IsNone())
			{
				Script.Add(FString::Printf(TEXT("_expect(retargeter_controller.set_parent_override_set(%s, %s), True, 'set_parent_override_set')"), *SetLiteral, *ToPythonString(ParentSet)));
			}
			if (Set && Set->DisplayOrder != HighestRootOrder + 1)
			{
				Script.AddUnsettable(FString::Printf(TEXT("OverrideSets[%s].DisplayOrder"), *SetLiteral),
					FString::Printf(TEXT("no controller function sets a display order; made in this order, the set gets %d, not %d"), HighestRootOrder + 1, Set->DisplayOrder));
			}
		}
		for (const FName OverrideSet : OverrideSets)
		{
			const FString SetName = ToPythonString(OverrideSet);
			Script.Add(FString::Printf(TEXT("retargeter_controller.set_override_set_active_by_default(%s, %s)"), *SetName, ToPythonBool(Controller->GetOverrideSetActiveByDefault(OverrideSet))));
			for (const FName OpName : Controller->GetOpsWithOverrides(OverrideSet))
			{
				const FString Op = ToPythonString(OpName);
				for (const FString& PropertyPath : Controller->GetPropertyOverridePaths(OverrideSet, OpName))
				{
					const FString Path = ToPythonString(PropertyPath);
					Script.Add(FString::Printf(TEXT("_expect(retargeter_controller.add_property_override_to_op(%s, %s, %s), True, 'add_property_override_to_op')"), *SetName, *Op, *Path));
					Script.Add(FString::Printf(TEXT("_expect(retargeter_controller.set_property_override_value(%s, %s, %s, %s), True, 'set_property_override_value')"),
						*SetName, *Op, *Path, *ToPythonString(Controller->GetPropertyOverrideValue(OverrideSet, OpName, PropertyPath))));
					const FName Curve = Controller->GetCurveBoundToPropertyOverride(OverrideSet, OpName, PropertyPath);
					if (!Curve.IsNone())
					{
						Script.Add(FString::Printf(TEXT("_expect(retargeter_controller.bind_property_override_to_curve(%s, %s, %s, %s), True, 'bind_property_override_to_curve')"), *ToPythonString(Curve), *SetName, *Op, *Path));
					}
					const FName BoundVariable = Controller->GetVariableBoundToPropertyOverride(OverrideSet, OpName, PropertyPath);
					if (!BoundVariable.IsNone())
					{
						Script.Add(FString::Printf(TEXT("_expect(retargeter_controller.bind_property_override_to_variable(%s, %s, %s, %s), True, 'bind_property_override_to_variable')"), *ToPythonString(BoundVariable), *SetName, *Op, *Path));
					}
				}
			}
		}

		// retarget profiles stored on the asset: no controller function adds them
		if (const FMapProperty* ProfilesProperty = CastField<FMapProperty>(UIKRetargeter::StaticClass()->FindPropertyByName(TEXT("Profiles"))))
		{
			FScriptMapHelper Profiles(ProfilesProperty, ProfilesProperty->ContainerPtrToValuePtr<void>(&InRetargeter));
			for (int32 Index = 0; Index < Profiles.GetMaxIndex(); ++Index)
			{
				if (Profiles.IsValidIndex(Index))
				{
					Script.AddUnsettable(FString::Printf(TEXT("Profiles[%s]"), *ToPythonString(ExportValueText(*ProfilesProperty->KeyProp, Profiles.GetKeyPtr(Index)))),
						TEXT("no controller function adds a retarget profile to the asset"));
				}
			}
		}
		if (const FNameProperty* CurrentProfileProperty = CastField<FNameProperty>(UIKRetargeter::StaticClass()->FindPropertyByName(TEXT("CurrentProfile"))))
		{
			if (!CurrentProfileProperty->GetPropertyValue_InContainer(&InRetargeter).IsNone())
			{
				Script.AddUnsettable(TEXT("CurrentProfile"), TEXT("no controller function sets the current retarget profile"));
			}
		}

		AddFinish(Script);
		return Script;
	}

	// Walks the reflected properties of two assets and lists each difference by its path. See UIKRigPythonEmitter for what it ignores.
	class FComparer
	{
	public:
		FComparer(const UObject& InRoot, const UObject& InOtherRoot, TArray<FString>& OutDifferences)
			: Root(InRoot)
			, OtherRoot(InOtherRoot)
			, Differences(OutDifferences)
		{
		}

		void CompareObjects(const UObject& InObject, const UObject& InOtherObject, const FString& InPath)
		{
			if (InObject.GetClass() != InOtherObject.GetClass())
			{
				Report(InPath, InObject.GetClass()->GetName(), InOtherObject.GetClass()->GetName());
				return;
			}
			CompareStruct(*InObject.GetClass(), &InObject, &InOtherObject, InPath);
		}

	private:
		static bool IsIgnored(const FProperty& InProperty)
		{
			if (InProperty.HasAnyPropertyFlags(CPF_Transient) || IsDeprecatedProperty(InProperty))
			{
				return true;
			}
			// the IK Rig skeleton's working state: the pose the rig last ran and the mesh it was last initialized with
			if (InProperty.GetOwnerStruct() == FIKRigSkeleton::StaticStruct())
			{
				static const FName WorkingState[] = { TEXT("CurrentPoseGlobal"), TEXT("CurrentPoseLocal"), TEXT("SkeletalMesh") };
				if (MakeArrayView(WorkingState).Contains(InProperty.GetFName()))
				{
					return true;
				}
			}
			const FStructProperty* StructProperty = CastField<FStructProperty>(&InProperty);
			return StructProperty && StructProperty->Struct == TBaseStructure<FGuid>::Get();
		}

		// floating point values that differ only in their last digits (a pose computed again from the mesh, a quaternion normalized again) are equal
		static bool AreNearlyEqual(const FProperty& InProperty, const void* InValue, const void* InOtherValue, bool& bOutIsFloatingPoint)
		{
			const FNumericProperty* NumericProperty = CastField<FNumericProperty>(&InProperty);
			bOutIsFloatingPoint = NumericProperty && NumericProperty->IsFloatingPoint();
			if (!bOutIsFloatingPoint)
			{
				return false;
			}
			const double Value = NumericProperty->GetFloatingPointPropertyValue(InValue);
			const double OtherValue = NumericProperty->GetFloatingPointPropertyValue(InOtherValue);
			const double Difference = FMath::Abs(Value - OtherValue);
			return Difference <= FloatAbsoluteTolerance || Difference <= FloatRelativeTolerance * FMath::Max(FMath::Abs(Value), FMath::Abs(OtherValue));
		}

		static FString JoinPath(const FString& InPath, const FString& InName)
		{
			return InPath.IsEmpty() ? InName : InPath + TEXT(".") + InName;
		}

		void Report(const FString& InPath, const FString& InValue, const FString& InOtherValue)
		{
			Differences.Add(FString::Printf(TEXT("%s: %s | %s"), InPath.IsEmpty() ? TEXT("(asset)") : *InPath, *InValue, *InOtherValue));
		}

		void CompareStruct(const UStruct& InStruct, const void* InValue, const void* InOtherValue, const FString& InPath)
		{
			for (TFieldIterator<FProperty> PropertyIt(&InStruct); PropertyIt; ++PropertyIt)
			{
				const FProperty* Property = *PropertyIt;
				if (!Property || IsIgnored(*Property))
				{
					continue;
				}
				for (int32 ArrayIndex = 0; ArrayIndex < Property->ArrayDim; ++ArrayIndex)
				{
					const FString Path = Property->ArrayDim > 1
						? FString::Printf(TEXT("%s[%d]"), *JoinPath(InPath, Property->GetName()), ArrayIndex)
						: JoinPath(InPath, Property->GetName());
					CompareValues(*Property, Property->ContainerPtrToValuePtr<void>(InValue, ArrayIndex), Property->ContainerPtrToValuePtr<void>(InOtherValue, ArrayIndex), Path);
				}
			}
		}

		void CompareInstancedStructs(const FInstancedStruct& InValue, const FInstancedStruct& InOtherValue, const FString& InPath)
		{
			const UScriptStruct* Type = InValue.GetScriptStruct();
			const UScriptStruct* OtherType = InOtherValue.GetScriptStruct();
			if (Type != OtherType)
			{
				Report(InPath, GetPathNameSafe(Type), GetPathNameSafe(OtherType));
				return;
			}
			if (Type && InValue.GetMemory() && InOtherValue.GetMemory())
			{
				CompareStruct(*Type, InValue.GetMemory(), InOtherValue.GetMemory(), InPath);
			}
		}

		void ComparePropertyBags(const FInstancedPropertyBag& InValue, const FInstancedPropertyBag& InOtherValue, const FString& InPath)
		{
			const UPropertyBag* Bag = InValue.GetPropertyBagStruct();
			const UPropertyBag* OtherBag = InOtherValue.GetPropertyBagStruct();
			const TConstArrayView<FPropertyBagPropertyDesc> Descs = Bag ? Bag->GetPropertyDescs() : TConstArrayView<FPropertyBagPropertyDesc>();
			const TConstArrayView<FPropertyBagPropertyDesc> OtherDescs = OtherBag ? OtherBag->GetPropertyDescs() : TConstArrayView<FPropertyBagPropertyDesc>();
			const void* Memory = InValue.GetValue().GetMemory();
			const void* OtherMemory = InOtherValue.GetValue().GetMemory();

			for (int32 Index = 0; Index < Descs.Num(); ++Index)
			{
				const FPropertyBagPropertyDesc& Desc = Descs[Index];
				const FString Path = FString::Printf(TEXT("%s['%s']"), *InPath, *Desc.Name.ToString());
				const int32 OtherIndex = OtherDescs.IndexOfByPredicate([&Desc](const FPropertyBagPropertyDesc& InOtherDesc) { return InOtherDesc.Name == Desc.Name; });
				if (OtherIndex == INDEX_NONE)
				{
					Report(Path, TEXT("present"), TEXT("missing"));
					continue;
				}
				if (OtherIndex != Index)
				{
					Report(Path + TEXT(" (position)"), FString::FromInt(Index), FString::FromInt(OtherIndex));
				}
				const FPropertyBagPropertyDesc& OtherDesc = OtherDescs[OtherIndex];
				if (!Desc.CachedProperty || !OtherDesc.CachedProperty || !Desc.CachedProperty->SameType(OtherDesc.CachedProperty) || Desc.ValueTypeObject != OtherDesc.ValueTypeObject)
				{
					Report(Path + TEXT(" (type)"),
						Desc.CachedProperty ? Desc.CachedProperty->GetCPPType() + TEXT(" ") + GetPathNameSafe(Desc.ValueTypeObject) : FString(TEXT("none")),
						OtherDesc.CachedProperty ? OtherDesc.CachedProperty->GetCPPType() + TEXT(" ") + GetPathNameSafe(OtherDesc.ValueTypeObject) : FString(TEXT("none")));
					continue;
				}
				if (Memory && OtherMemory)
				{
					CompareValues(*Desc.CachedProperty, Desc.CachedProperty->ContainerPtrToValuePtr<void>(Memory), OtherDesc.CachedProperty->ContainerPtrToValuePtr<void>(OtherMemory), Path);
				}
			}
			for (const FPropertyBagPropertyDesc& OtherDesc : OtherDescs)
			{
				if (!Descs.ContainsByPredicate([&OtherDesc](const FPropertyBagPropertyDesc& InDesc) { return InDesc.Name == OtherDesc.Name; }))
				{
					Report(FString::Printf(TEXT("%s['%s']"), *InPath, *OtherDesc.Name.ToString()), TEXT("missing"), TEXT("present"));
				}
			}
		}

		// per-chain settings are matched by their target chain: the ops keep them in the order of their IK Rig's chains, which is not a setting
		void CompareChainKeyedArrays(const FArrayProperty& InProperty, FScriptArrayHelper& InArray, FScriptArrayHelper& InOtherArray, const FString& InPath)
		{
			const FStructProperty* Inner = CastField<FStructProperty>(InProperty.Inner);
			const FNameProperty* KeyProperty = Inner ? CastField<FNameProperty>(Inner->Struct->FindPropertyByName(TEXT("TargetChainName"))) : nullptr;
			if (!Inner || !KeyProperty)
			{
				return;
			}
			TMap<FName, int32> OtherIndices;
			for (int32 Index = 0; Index < InOtherArray.Num(); ++Index)
			{
				OtherIndices.Add(KeyProperty->GetPropertyValue_InContainer(InOtherArray.GetRawPtr(Index)), Index);
			}
			for (int32 Index = 0; Index < InArray.Num(); ++Index)
			{
				const FName Key = KeyProperty->GetPropertyValue_InContainer(InArray.GetRawPtr(Index));
				const FString Path = FString::Printf(TEXT("%s['%s']"), *InPath, *Key.ToString());
				int32 OtherIndex = INDEX_NONE;
				if (OtherIndices.RemoveAndCopyValue(Key, OtherIndex))
				{
					CompareValues(*Inner, InArray.GetRawPtr(Index), InOtherArray.GetRawPtr(OtherIndex), Path);
				}
				else
				{
					Report(Path, TEXT("present"), TEXT("missing"));
				}
			}
			for (const TPair<FName, int32>& OtherIndex : OtherIndices)
			{
				Report(FString::Printf(TEXT("%s['%s']"), *InPath, *OtherIndex.Key.ToString()), TEXT("missing"), TEXT("present"));
			}
		}

		void CompareObjectReferences(const FObjectPropertyBase& InProperty, const void* InValue, const void* InOtherValue, const FString& InPath)
		{
			const UObject* Object = InProperty.GetObjectPropertyValue(InValue);
			const UObject* OtherObject = InProperty.GetObjectPropertyValue(InOtherValue);
			if (Object == &Root && OtherObject == &OtherRoot)
			{
				return;
			}
			// an object each asset owns (a goal) is compared by its properties
			if (Object && OtherObject && Object->IsIn(&Root) && OtherObject->IsIn(&OtherRoot))
			{
				CompareObjects(*Object, *OtherObject, InPath);
				return;
			}
			const FString ObjectPath = GetPathNameSafe(Object);
			const FString OtherObjectPath = GetPathNameSafe(OtherObject);
			if (ObjectPath != OtherObjectPath)
			{
				Report(InPath, ObjectPath, OtherObjectPath);
			}
		}

		void CompareValues(const FProperty& InProperty, const void* InValue, const void* InOtherValue, const FString& InPath)
		{
			if (const FStructProperty* StructProperty = CastField<FStructProperty>(&InProperty))
			{
				if (StructProperty->Struct == TBaseStructure<FInstancedStruct>::Get())
				{
					CompareInstancedStructs(*static_cast<const FInstancedStruct*>(InValue), *static_cast<const FInstancedStruct*>(InOtherValue), InPath);
					return;
				}
				if (StructProperty->Struct == TBaseStructure<FInstancedPropertyBag>::Get())
				{
					ComparePropertyBags(*static_cast<const FInstancedPropertyBag*>(InValue), *static_cast<const FInstancedPropertyBag*>(InOtherValue), InPath);
					return;
				}
				// a struct with reflected fields is compared field by field, to name the field that differs
				if (TFieldIterator<FProperty>(StructProperty->Struct))
				{
					CompareStruct(*StructProperty->Struct, InValue, InOtherValue, InPath);
					return;
				}
			}
			else if (const FArrayProperty* ArrayProperty = CastField<FArrayProperty>(&InProperty))
			{
				FScriptArrayHelper Array(ArrayProperty, InValue);
				FScriptArrayHelper OtherArray(ArrayProperty, InOtherValue);
				if (IsChainKeyedArray(*ArrayProperty))
				{
					CompareChainKeyedArrays(*ArrayProperty, Array, OtherArray, InPath);
					return;
				}
				if (Array.Num() != OtherArray.Num())
				{
					Report(InPath + TEXT(" (count)"), FString::FromInt(Array.Num()), FString::FromInt(OtherArray.Num()));
				}
				for (int32 Index = 0; Index < FMath::Min(Array.Num(), OtherArray.Num()); ++Index)
				{
					CompareValues(*ArrayProperty->Inner, Array.GetRawPtr(Index), OtherArray.GetRawPtr(Index), FString::Printf(TEXT("%s[%d]"), *InPath, Index));
				}
				return;
			}
			else if (const FMapProperty* MapProperty = CastField<FMapProperty>(&InProperty))
			{
				FScriptMapHelper Map(MapProperty, InValue);
				FScriptMapHelper OtherMap(MapProperty, InOtherValue);
				TMap<FString, int32> OtherKeys;
				for (int32 Index = 0; Index < OtherMap.GetMaxIndex(); ++Index)
				{
					if (OtherMap.IsValidIndex(Index))
					{
						OtherKeys.Add(ExportValueText(*MapProperty->KeyProp, OtherMap.GetKeyPtr(Index)), Index);
					}
				}
				for (int32 Index = 0; Index < Map.GetMaxIndex(); ++Index)
				{
					if (!Map.IsValidIndex(Index))
					{
						continue;
					}
					const FString Key = ExportValueText(*MapProperty->KeyProp, Map.GetKeyPtr(Index));
					const FString Path = FString::Printf(TEXT("%s['%s']"), *InPath, *Key);
					int32 OtherIndex = INDEX_NONE;
					if (OtherKeys.RemoveAndCopyValue(Key, OtherIndex))
					{
						CompareValues(*MapProperty->ValueProp, Map.GetValuePtr(Index), OtherMap.GetValuePtr(OtherIndex), Path);
					}
					else
					{
						Report(Path, TEXT("present"), TEXT("missing"));
					}
				}
				for (const TPair<FString, int32>& OtherKey : OtherKeys)
				{
					Report(FString::Printf(TEXT("%s['%s']"), *InPath, *OtherKey.Key), TEXT("missing"), TEXT("present"));
				}
				return;
			}
			else if (const FSetProperty* SetProperty = CastField<FSetProperty>(&InProperty))
			{
				FScriptSetHelper Set(SetProperty, InValue);
				FScriptSetHelper OtherSet(SetProperty, InOtherValue);
				TSet<FString> Elements;
				TSet<FString> OtherElements;
				for (int32 Index = 0; Index < Set.GetMaxIndex(); ++Index)
				{
					if (Set.IsValidIndex(Index))
					{
						Elements.Add(ExportValueText(*SetProperty->ElementProp, Set.GetElementPtr(Index)));
					}
				}
				for (int32 Index = 0; Index < OtherSet.GetMaxIndex(); ++Index)
				{
					if (OtherSet.IsValidIndex(Index))
					{
						OtherElements.Add(ExportValueText(*SetProperty->ElementProp, OtherSet.GetElementPtr(Index)));
					}
				}
				for (const FString& Element : Elements.Difference(OtherElements))
				{
					Report(FString::Printf(TEXT("%s{%s}"), *InPath, *Element), TEXT("present"), TEXT("missing"));
				}
				for (const FString& Element : OtherElements.Difference(Elements))
				{
					Report(FString::Printf(TEXT("%s{%s}"), *InPath, *Element), TEXT("missing"), TEXT("present"));
				}
				return;
			}
			else if (const FSoftObjectProperty* SoftObjectProperty = CastField<FSoftObjectProperty>(&InProperty))
			{
				const FSoftObjectPath Path = SoftObjectProperty->GetPropertyValue(InValue).ToSoftObjectPath();
				const FSoftObjectPath OtherPath = SoftObjectProperty->GetPropertyValue(InOtherValue).ToSoftObjectPath();
				if (Path != OtherPath)
				{
					Report(InPath, Path.ToString(), OtherPath.ToString());
				}
				return;
			}
			else if (const FObjectPropertyBase* ObjectProperty = CastField<FObjectPropertyBase>(&InProperty))
			{
				CompareObjectReferences(*ObjectProperty, InValue, InOtherValue, InPath);
				return;
			}

			bool bIsFloatingPoint = false;
			const bool bNearlyEqual = AreNearlyEqual(InProperty, InValue, InOtherValue, bIsFloatingPoint);
			if (bIsFloatingPoint ? !bNearlyEqual : !InProperty.Identical(InValue, InOtherValue, PPF_None))
			{
				Report(InPath, ExportValueText(InProperty, InValue), ExportValueText(InProperty, InOtherValue));
			}
		}

		const UObject& Root;
		const UObject& OtherRoot;
		TArray<FString>& Differences;
	};

	static TArray<FString> CompareAssets(const UObject& InAsset, const UObject& InOtherAsset)
	{
		TArray<FString> Differences;
		FComparer Comparer(InAsset, InOtherAsset, Differences);
		Comparer.CompareObjects(InAsset, InOtherAsset, FString());
		return Differences;
	}
}

TArray<FString> UIKRigPythonEmitter::GenerateIKRigPythonCommands(const UIKRigDefinition* InIKRig, const FString& InPackagePath, const FString& InAssetName)
{
	using namespace UE::IKRigEditor::PythonEmitterPrivate;
	if (!InIKRig)
	{
		RefuseScriptCall(TEXT("GenerateIKRigPythonCommands"), TEXT("No IK Rig was given."));
		return TArray<FString>();
	}
	if (!CheckDestination(TEXT("GenerateIKRigPythonCommands"), InPackagePath, InAssetName))
	{
		return TArray<FString>();
	}
	return EmitIKRig(*InIKRig, InPackagePath, InAssetName).Lines;
}

TArray<FString> UIKRigPythonEmitter::GetIKRigUnsettableFields(const UIKRigDefinition* InIKRig)
{
	using namespace UE::IKRigEditor::PythonEmitterPrivate;
	if (!InIKRig)
	{
		RefuseScriptCall(TEXT("GetIKRigUnsettableFields"), TEXT("No IK Rig was given."));
		return TArray<FString>();
	}
	return EmitIKRig(*InIKRig, TEXT("/Game"), InIKRig->GetName()).Unsettable;
}

TArray<FString> UIKRigPythonEmitter::GenerateRetargeterPythonCommands(const UIKRetargeter* InRetargeter, const FString& InPackagePath, const FString& InAssetName)
{
	using namespace UE::IKRigEditor::PythonEmitterPrivate;
	if (!InRetargeter)
	{
		RefuseScriptCall(TEXT("GenerateRetargeterPythonCommands"), TEXT("No IK Retargeter was given."));
		return TArray<FString>();
	}
	if (!CheckDestination(TEXT("GenerateRetargeterPythonCommands"), InPackagePath, InAssetName))
	{
		return TArray<FString>();
	}
	return EmitRetargeter(*InRetargeter, InPackagePath, InAssetName).Lines;
}

TArray<FString> UIKRigPythonEmitter::GetRetargeterUnsettableFields(const UIKRetargeter* InRetargeter)
{
	using namespace UE::IKRigEditor::PythonEmitterPrivate;
	if (!InRetargeter)
	{
		RefuseScriptCall(TEXT("GetRetargeterUnsettableFields"), TEXT("No IK Retargeter was given."));
		return TArray<FString>();
	}
	return EmitRetargeter(*InRetargeter, TEXT("/Game"), InRetargeter->GetName()).Unsettable;
}

TArray<FString> UIKRigPythonEmitter::CompareIKRigs(const UIKRigDefinition* InIKRig, const UIKRigDefinition* InOtherIKRig)
{
	using namespace UE::IKRigEditor::PythonEmitterPrivate;
	if (!InIKRig || !InOtherIKRig)
	{
		RefuseScriptCall(TEXT("CompareIKRigs"), TEXT("Two IK Rigs are needed to compare; one of them is None."));
		return TArray<FString>();
	}
	return CompareAssets(*InIKRig, *InOtherIKRig);
}

TArray<FString> UIKRigPythonEmitter::CompareRetargeters(const UIKRetargeter* InRetargeter, const UIKRetargeter* InOtherRetargeter)
{
	using namespace UE::IKRigEditor::PythonEmitterPrivate;
	if (!InRetargeter || !InOtherRetargeter)
	{
		RefuseScriptCall(TEXT("CompareRetargeters"), TEXT("Two IK Retargeters are needed to compare; one of them is None."));
		return TArray<FString>();
	}
	return CompareAssets(*InRetargeter, *InOtherRetargeter);
}
