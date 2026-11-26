// Copyright Epic Games, Inc. All Rights Reserved.

#include "EditApi/NiagaraEditApiCodeModules.h"

#include "Algo/Transform.h"
#include "AssetOperations/NiagaraCodeModuleAssetOperations.h"
#include "AssetOperations/NiagaraModuleAssetOperations.h"
#include "CustomCode/NiagaraCustomCodeCompiler.h"
#include "EditApi/NiagaraEditApiLiterals.h"
#include "EditApi/NiagaraEditApiUtilities.h"
#include "Editor.h"
#include "NiagaraDataInterface.h"
#include "NiagaraEditorModule.h"
#include "NiagaraEmitterHandle.h"
#include "NiagaraNodeCustomCode.h"
#include "NiagaraScript.h"
#include "NiagaraSystem.h"
#include "Subsystems/AssetEditorSubsystem.h"
#include "ViewModels/NiagaraScratchPadScriptViewModel.h"
#include "ViewModels/NiagaraScratchPadViewModel.h"
#include "ViewModels/NiagaraScriptGraphViewModel.h"
#include "ViewModels/NiagaraSystemEditorDocumentsViewModel.h"
#include "ViewModels/NiagaraSystemViewModel.h"
#include "ViewModels/TNiagaraViewModelManager.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(NiagaraEditApiCodeModules)

namespace NiagaraEditApiCodeModulesPrivate
{
	using UE::Niagara::AssetOperations::FCodeModuleDefinition;
	using UE::Niagara::AssetOperations::FCodeModuleParameter;
	using UE::Niagara::EditApi::RaiseError;

	TArray<FNiagaraApiCodeFunction> ToApiFunctions(TConstArrayView<UE::Niagara::CustomCode::FFunctionInfo> Infos)
	{
		TArray<FNiagaraApiCodeFunction> Functions;
		for (const UE::Niagara::CustomCode::FFunctionInfo& Info : Infos)
		{
			FNiagaraApiCodeFunction& Function = Functions.AddDefaulted_GetRef();
			Function.Signature = Info.Signature;
			Function.bChangesData = Info.bChangesData;
			Function.UnsupportedReason = Info.UnsupportedReason;
			Function.Description = Info.Description;
		}
		return Functions;
	}

	FString JoinErrors(TConstArrayView<FText> Errors)
	{
		return FString::JoinBy(Errors, TEXT("\n"), [](const FText& Error) { return Error.ToString(); });
	}

	bool ToNativeParameters(TConstArrayView<FNiagaraApiCodeModuleParameter> Parameters, TArray<FCodeModuleParameter>& OutParameters, FString& OutError)
	{
		for (const FNiagaraApiCodeModuleParameter& Parameter : Parameters)
		{
			FNiagaraVariableBase Variable;
			FString Error;
			if (!Parameter.Variable.ToVariable(Variable, Error))
			{
				OutError = FString::Printf(TEXT("'%s': %s"), *Parameter.Variable.Name.ToString(), *Error);
				return false;
			}

			FCodeModuleParameter& Native = OutParameters.Add_GetRef({ FNiagaraVariable(Variable), Parameter.CodeName });
			// A default constructed literal has no type, which is what leaving the default out gives.
			if (Parameter.Default.Type.ClassStructOrEnum == nullptr)
			{
				continue;
			}
			FNiagaraTypeDefinition DefaultType;
			FNiagaraVariant DefaultValue;
			if (!Parameter.Default.ToStorage(DefaultType, DefaultValue, Error))
			{
				OutError = FString::Printf(TEXT("The default of '%s': %s"), *Parameter.Variable.Name.ToString(), *Error);
				return false;
			}
			if (DefaultType != Variable.GetType())
			{
				OutError = FString::Printf(TEXT("The default of '%s' must be a %s, not %s."), *Parameter.Variable.Name.ToString(), *UNiagaraEditApiLiterals::DescribeType(Variable.GetType()), *Parameter.Default.Type.ToDisplayString());
				return false;
			}
			if (DefaultValue.GetMode() != ENiagaraVariantMode::Bytes || DefaultValue.GetNumBytes() != Variable.GetType().GetSize())
			{
				OutError = FString::Printf(TEXT("'%s' takes no default; data interface and object inputs use the stack's default."), *Parameter.Variable.Name.ToString());
				return false;
			}
			Native.Variable.SetData(DefaultValue.GetBytes());
		}
		return true;
	}

	bool ToNative(const FNiagaraApiCodeModuleDefinition& Definition, FCodeModuleDefinition& OutDefinition, FString& OutError)
	{
		OutDefinition.Code = Definition.Code;
		if (!ToNativeParameters(Definition.Inputs, OutDefinition.Inputs, OutError) || !ToNativeParameters(Definition.Outputs, OutDefinition.Outputs, OutError))
		{
			return false;
		}

		const TArray<ENiagaraEditApiScriptUsage> DefaultUsages = { ENiagaraEditApiScriptUsage::ParticleSpawn, ENiagaraEditApiScriptUsage::ParticleUpdate };
		for (ENiagaraEditApiScriptUsage Usage : Definition.Usages.IsEmpty() ? DefaultUsages : Definition.Usages)
		{
			ENiagaraScriptUsage StackUsage;
			if (!UE::Niagara::EditApi::ToStackUsage(Usage, StackUsage))
			{
				OutError = FString::Printf(TEXT("%s is not a stack a module can be added to."), *StaticEnum<ENiagaraEditApiScriptUsage>()->GetNameStringByValue(static_cast<int64>(Usage)));
				return false;
			}
			OutDefinition.ModuleUsageBitmask |= 1 << static_cast<int32>(StackUsage);
		}
		return true;
	}

	// Open editors are told of this area's edits here, not by the native operations, which only edit asset data. The clean route, native
	// notifications the editors subscribe to, is recorded as debt.

	/** Calls Visit with the scratch pads of each system editor open on the system, and the view of the script there if it has one. */
	void ForEachOpenScratchPad(UNiagaraSystem& System, UNiagaraScript& Script, TFunctionRef<void(FNiagaraSystemViewModel&, UNiagaraScratchPadViewModel&, FNiagaraScratchPadScriptViewModel*)> Visit)
	{
		TArray<TSharedPtr<FNiagaraSystemViewModel>> OpenViewModels;
		TNiagaraViewModelManager<UNiagaraSystem, FNiagaraSystemViewModel>::GetAllViewModelsForObject(&System, OpenViewModels);
		for (const TSharedPtr<FNiagaraSystemViewModel>& OpenViewModel : OpenViewModels)
		{
			if (UNiagaraScratchPadViewModel* OpenScratchPads = OpenViewModel.IsValid() ? OpenViewModel->GetScriptScratchPadViewModel() : nullptr)
			{
				Visit(*OpenViewModel, *OpenScratchPads, OpenScratchPads->GetViewModelForScript(&Script).Get());
			}
		}
	}

	/** Why an open editor stops the script being changed: unapplied edits to the scratch pad, or a script editor's copy of the asset, which it cannot reload. */
	FString GetOpenEditorConflict(UNiagaraScript& Script)
	{
		if (UNiagaraSystem* OwningSystem = Cast<UNiagaraSystem>(Script.GetOuter()))
		{
			bool bHasUnappliedEdits = false;
			ForEachOpenScratchPad(*OwningSystem, Script, [&bHasUnappliedEdits](FNiagaraSystemViewModel&, UNiagaraScratchPadViewModel&, FNiagaraScratchPadScriptViewModel* OpenScratchPad)
			{
				bHasUnappliedEdits |= OpenScratchPad != nullptr && OpenScratchPad->HasUnappliedChanges();
			});
			return bHasUnappliedEdits ? FString::Printf(TEXT("Scratch pad '%s' has unapplied edits in the open system editor; apply or discard them first."), *Script.GetName()) : FString();
		}
		UAssetEditorSubsystem* AssetEditors = GEditor != nullptr ? GEditor->GetEditorSubsystem<UAssetEditorSubsystem>() : nullptr;
		return Script.IsAsset() && AssetEditors != nullptr && AssetEditors->FindEditorForAsset(&Script, false) != nullptr ? FString::Printf(TEXT("'%s' is open in a script editor; close it first."), *Script.GetPathName()) : FString();
	}

	/** Has the system editors open on the system rebuild their copy of a scratch pad changed here, as they do on undo and redo. */
	void ResetOpenScratchPad(UNiagaraSystem& System, UNiagaraScript& Script)
	{
		ForEachOpenScratchPad(System, Script, [&Script](FNiagaraSystemViewModel&, UNiagaraScratchPadViewModel& OpenScratchPads, FNiagaraScratchPadScriptViewModel* OpenScratchPad)
		{
			if (OpenScratchPad != nullptr)
			{
				OpenScratchPads.ResetScriptViewModel(Script);
			}
		});
	}

	/** Has the system editors open on the system close the graph tab of a scratch pad that was removed. */
	void CloseOpenScratchPad(UNiagaraSystem& System, UNiagaraScript& Script)
	{
		ForEachOpenScratchPad(System, Script, [](FNiagaraSystemViewModel& OpenViewModel, UNiagaraScratchPadViewModel&, FNiagaraScratchPadScriptViewModel* OpenScratchPad)
		{
			if (OpenScratchPad != nullptr && OpenViewModel.GetDocumentViewModel() != nullptr)
			{
				OpenViewModel.GetDocumentViewModel()->CloseChildScript(OpenScratchPad->GetGraphViewModel()->GetGraph());
			}
		});
	}

	/** Has the system editors open on the system list its scratch pads again, after one was added or removed. */
	void RefreshOpenScratchPads(UNiagaraSystem& System)
	{
		TArray<TSharedPtr<FNiagaraSystemViewModel>> OpenViewModels;
		TNiagaraViewModelManager<UNiagaraSystem, FNiagaraSystemViewModel>::GetAllViewModelsForObject(&System, OpenViewModels);
		for (const TSharedPtr<FNiagaraSystemViewModel>& OpenViewModel : OpenViewModels)
		{
			if (UNiagaraScratchPadViewModel* OpenScratchPads = OpenViewModel.IsValid() ? OpenViewModel->GetScriptScratchPadViewModel() : nullptr)
			{
				OpenScratchPads->RefreshScriptViewModels();
			}
		}
	}

	FNiagaraApiCodeModuleParameter FromNative(const FCodeModuleParameter& Parameter)
	{
		FNiagaraApiCodeModuleParameter Api;
		Api.Variable = FNiagaraApiVariableDescriptor::FromVariable(Parameter.Variable);
		Api.CodeName = Parameter.CodeName;
		if (Parameter.Variable.IsDataAllocated())
		{
			Api.Default = FNiagaraApiLiteral(Parameter.Variable.GetType(), FNiagaraVariant(Parameter.Variable.GetData(), Parameter.Variable.GetType().GetSize()));
		}
		return Api;
	}
}

TArray<UNiagaraScript*> UNiagaraEditApiCodeModules::GetScratchModules(const UNiagaraSystem* System) const
{
	using namespace NiagaraEditApiCodeModulesPrivate;
	if (System == nullptr)
	{
		return RaiseError<TArray<UNiagaraScript*>>(TEXT("System is null."));
	}
	TArray<UNiagaraScript*> Modules;
	for (UNiagaraScript* Script : System->ScratchPadScripts)
	{
		if (Script != nullptr && Script->GetUsage() == ENiagaraScriptUsage::Module)
		{
			Modules.Add(Script);
		}
	}
	return Modules;
}

UNiagaraScript* UNiagaraEditApiCodeModules::CreateScratchModule(UNiagaraSystem* System, FName Name, const FNiagaraApiCodeModuleDefinition& Definition, bool bShouldTransact)
{
	using namespace NiagaraEditApiCodeModulesPrivate;
	if (System == nullptr)
	{
		return RaiseError<UNiagaraScript*>(TEXT("System is null."));
	}
	// The native operation refuses the name too; here the refusal also says how to change the scratch pad instead.
	if (System->ScratchPadScripts.ContainsByPredicate([Name](const UNiagaraScript* Script) { return Script != nullptr && Script->GetFName() == Name; }))
	{
		return RaiseError<UNiagaraScript*>(FString::Printf(TEXT("Cannot create '%s': '%s' already has a scratch pad named '%s'; set_code_module replaces its definition."), *Name.ToString(), *System->GetPathName(), *Name.ToString()));
	}
	FCodeModuleDefinition NativeDefinition;
	FString Error;
	if (!ToNative(Definition, NativeDefinition, Error))
	{
		return RaiseError<UNiagaraScript*>(FString::Printf(TEXT("Cannot create '%s': %s"), *Name.ToString(), *Error));
	}
	TArray<FText> Errors;
	UNiagaraScript* Module = UE::Niagara::AssetOperations::CreateScratchCodeModule(*System, Name, NativeDefinition, Errors, bShouldTransact);
	if (Module == nullptr)
	{
		return RaiseError<UNiagaraScript*>(FString::Printf(TEXT("Cannot create '%s':\n%s"), *Name.ToString(), *JoinErrors(Errors)));
	}
	RefreshOpenScratchPads(*System);
	return Module;
}

void UNiagaraEditApiCodeModules::SetCodeModule(UNiagaraScript* Module, const FNiagaraApiCodeModuleDefinition& Definition, bool bShouldTransact)
{
	using namespace NiagaraEditApiCodeModulesPrivate;
	if (Module == nullptr)
	{
		RaiseError<void>(TEXT("Module is null."));
		return;
	}
	FCodeModuleDefinition NativeDefinition;
	FString Error;
	if (!ToNative(Definition, NativeDefinition, Error))
	{
		RaiseError<void>(FString::Printf(TEXT("Cannot set '%s': %s"), *Module->GetName(), *Error));
		return;
	}
	const FString Conflict = GetOpenEditorConflict(*Module);
	if (!Conflict.IsEmpty())
	{
		RaiseError<void>(FString::Printf(TEXT("Cannot set '%s':\n%s"), *Module->GetName(), *Conflict));
		return;
	}
	TArray<FText> Errors;
	if (!UE::Niagara::AssetOperations::SetCodeModule(*Module, NativeDefinition, Errors, bShouldTransact))
	{
		RaiseError<void>(FString::Printf(TEXT("Cannot set '%s':\n%s"), *Module->GetName(), *JoinErrors(Errors)));
		return;
	}
	if (UNiagaraSystem* OwningSystem = Cast<UNiagaraSystem>(Module->GetOuter()))
	{
		ResetOpenScratchPad(*OwningSystem, *Module);
	}
}

TArray<FString> UNiagaraEditApiCodeModules::ValidateCodeModule(const FNiagaraApiCodeModuleDefinition& Definition) const
{
	using namespace NiagaraEditApiCodeModulesPrivate;
	FCodeModuleDefinition NativeDefinition;
	FString Error;
	if (!ToNative(Definition, NativeDefinition, Error))
	{
		return { Error };
	}
	TArray<FText> Errors;
	UE::Niagara::AssetOperations::CompileCodeModuleDefinition(NativeDefinition, Errors);
	TArray<FString> Problems;
	Algo::Transform(Errors, Problems, [](const FText& Problem) { return Problem.ToString(); });
	return Problems;
}

TArray<FNiagaraApiCodeFunction> UNiagaraEditApiCodeModules::GetDataInterfaceFunctions(const FNiagaraApiTypeDescriptor& Type) const
{
	using namespace NiagaraEditApiCodeModulesPrivate;
	const UClass* Class = Cast<UClass>(Type.ClassStructOrEnum);
	if (Class == nullptr || !Class->IsChildOf<UNiagaraDataInterface>())
	{
		return RaiseError<TArray<FNiagaraApiCodeFunction>>(FString::Printf(TEXT("%s is not a data interface type."), *Type.ToDisplayString()));
	}
	if (Class->HasAnyClassFlags(CLASS_Abstract))
	{
		return RaiseError<TArray<FNiagaraApiCodeFunction>>(FString::Printf(TEXT("%s is abstract; pass the type of a data interface an input can hold."), *Type.ToDisplayString()));
	}
	return NiagaraEditApiCodeModulesPrivate::ToApiFunctions(UE::Niagara::CustomCode::GetDataInterfaceFunctions(Class));
}

TArray<FNiagaraApiCodeFunction> UNiagaraEditApiCodeModules::GetGlobalFunctions() const
{
	return NiagaraEditApiCodeModulesPrivate::ToApiFunctions(UE::Niagara::CustomCode::GetGlobalFunctions());
}

FString UNiagaraEditApiCodeModules::DescribeFunctionScript(const UNiagaraScript* Script) const
{
	using namespace NiagaraEditApiCodeModulesPrivate;
	using namespace UE::Niagara::CustomCode;
	if (Script == nullptr)
	{
		return RaiseError<FString>(TEXT("Script is null."));
	}
	FString Line;
	FText Error;
	TArray<FImport> Imports;
	TArray<FImportedFunction> Functions;
	if (GetImportLine(Script->GetPathName(), Line, Error) && ParseImports(Line, Imports, Error))
	{
		UNiagaraNodeCustomCode::ResolveImportedFunctions(Imports, Functions);
	}
	if (Functions.Num() != 1)
	{
		return RaiseError<FString>(Error.IsEmpty() ? FString::Printf(TEXT("Cannot find the function script \"%s\"."), *Script->GetPathName()) : Error.ToString());
	}
	if (!Functions[0].UnsupportedReason.IsEmpty())
	{
		return RaiseError<FString>(FString::Printf(TEXT("\"%s\" cannot be imported: %s"), *Functions[0].Path, *Functions[0].UnsupportedReason));
	}
	FString FunctionSignature;
	FString ExampleCall;
	DescribeImportCall(Functions[0], FunctionSignature, ExampleCall);
	return FString::Printf(TEXT("%s\n// %s\n%s"), *Line, *FunctionSignature, *ExampleCall);
}

FNiagaraApiCodeModuleDefinition UNiagaraEditApiCodeModules::GetCodeModule(UNiagaraScript* Module) const
{
	using namespace NiagaraEditApiCodeModulesPrivate;
	if (Module == nullptr)
	{
		return RaiseError<FNiagaraApiCodeModuleDefinition>(TEXT("Module is null."));
	}
	FCodeModuleDefinition NativeDefinition;
	if (!UE::Niagara::AssetOperations::GetCodeModuleDefinition(*Module, NativeDefinition))
	{
		return RaiseError<FNiagaraApiCodeModuleDefinition>(FString::Printf(TEXT("'%s' is not a code module: its graph was not generated by code_modules, or has been edited since."), *Module->GetName()));
	}

	FNiagaraApiCodeModuleDefinition Definition;
	Algo::Transform(NativeDefinition.Inputs, Definition.Inputs, &FromNative);
	Algo::Transform(NativeDefinition.Outputs, Definition.Outputs, &FromNative);
	Definition.Code = NativeDefinition.Code;
	Definition.Usages = UE::Niagara::EditApi::GetModuleUsages(NativeDefinition.ModuleUsageBitmask);
	return Definition;
}

void UNiagaraEditApiCodeModules::RemoveScratchModule(UNiagaraSystem* System, UNiagaraScript* Module, bool bShouldTransact)
{
	using namespace NiagaraEditApiCodeModulesPrivate;
	if (System == nullptr || Module == nullptr)
	{
		RaiseError<void>(System == nullptr ? TEXT("System is null.") : TEXT("Module is null."));
		return;
	}
	const FString Conflict = Module->GetOuter() == System ? GetOpenEditorConflict(*Module) : FString();
	if (!Conflict.IsEmpty())
	{
		RaiseError<void>(FString::Printf(TEXT("Cannot remove '%s':\n%s"), *Module->GetName(), *Conflict));
		return;
	}
	TArray<FText> Errors;
	if (!UE::Niagara::AssetOperations::RemoveScratchModule(*System, *Module, Errors, bShouldTransact))
	{
		RaiseError<void>(FString::Printf(TEXT("Cannot remove '%s':\n%s"), *Module->GetName(), *JoinErrors(Errors)));
		return;
	}
	CloseOpenScratchPad(*System, *Module);
	RefreshOpenScratchPads(*System);
}

void UNiagaraEditApiCodeModules::AddToStack(UNiagaraSystem* System, const FNiagaraEmitterHandle& EmitterHandle, ENiagaraEditApiScriptUsage Usage, FGuid UsageId, UNiagaraScript* Module, int32 Index, bool bShouldTransact)
{
	using namespace NiagaraEditApiCodeModulesPrivate;
	if (System == nullptr || Module == nullptr)
	{
		RaiseError<void>(System == nullptr ? TEXT("System is null.") : TEXT("Module is null."));
		return;
	}
	ENiagaraScriptUsage StackUsage;
	if (!UE::Niagara::EditApi::ToStackUsage(Usage, StackUsage))
	{
		RaiseError<void>(FString::Printf(TEXT("%s names no module stack."), *StaticEnum<ENiagaraEditApiScriptUsage>()->GetNameStringByValue(static_cast<int64>(Usage))));
		return;
	}
	// An empty handle addresses the system's own stacks.
	const FGuid EmitterHandleId = EmitterHandle.GetId();
	FString HandleError;
	if (EmitterHandleId.IsValid() && !UE::Niagara::EditApi::FindEmitterHandle(*System, EmitterHandle, HandleError))
	{
		RaiseError<void>(HandleError);
		return;
	}
	FText Reason;
	if (!UE::Niagara::AssetOperations::CanAddModule(*System, EmitterHandleId, StackUsage, UsageId, *Module, Index, Reason))
	{
		RaiseError<void>(Reason.ToString());
		return;
	}
	TArray<FText> Errors;
	if (!UE::Niagara::AssetOperations::CanWriteCodeModuleOutputs(*System, EmitterHandleId, StackUsage, UsageId, *Module, Errors))
	{
		RaiseError<void>(JoinErrors(Errors));
		return;
	}
	UE::Niagara::AssetOperations::AddModule(*System, EmitterHandleId, StackUsage, UsageId, *Module, Index, bShouldTransact);
	// The open editor's stacks list their modules again; the native operation has already requested the compile a refresh would start.
	if (const TSharedPtr<FNiagaraSystemViewModel> OpenViewModel = FNiagaraEditorModule::Get().GetExistingViewModelForSystem(System))
	{
		OpenViewModel->RefreshAll();
	}
}
