// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Core/CascadeNiagaraConversionContexts.h"
#include "StructUtils/InstancedStruct.h"

#include "CascadeNiagaraConverterV2Module.h"
#include "Conversion/CascadeNiagaraConverterPaths.h"
#include "Conversion/CascadeNiagaraDistributions.h"
#include "Conversion/CascadeNiagaraScriptInputs.h"
#include "Conversion/CascadeNiagaraUtils.h"

#include "NiagaraClipboard.h"
#include "NiagaraCommon.h"
#include "NiagaraDataInterfaceCascadeEmitterParticles.h"
#include "NiagaraDataInterfaceCascadeEvents.h"
#include "NiagaraDataInterfaceParticleRead.h"
#include "NiagaraEditorUtilities.h"
#include "NiagaraGraph.h"
#include "NiagaraMessages.h"
#include "NiagaraMessageManager.h"
#include "NiagaraNodeFunctionCall.h"
#include "NiagaraNodeInput.h"
#include "NiagaraEmitterHandle.h"
#include "NiagaraScript.h"
#include "NiagaraScriptSource.h"
#include "NiagaraSettings.h"
#include "NiagaraSystem.h"
#include "NiagaraTypes.h"
#include "Stateless/NiagaraStatelessEmitter.h"

#include "Particles/Event/ParticleModuleEventGenerator.h"
#include "Particles/ParticleEmitter.h"

#include "ViewModels/NiagaraEmitterHandleViewModel.h"
#include "ViewModels/NiagaraEmitterViewModel.h"
#include "ViewModels/NiagaraSystemViewModel.h"
#include "ViewModels/Stack/NiagaraStackEntry.h"
#include "ViewModels/Stack/NiagaraStackEventScriptItemGroup.h"
#include "ViewModels/Stack/NiagaraStackFunctionInput.h"
#include "ViewModels/Stack/NiagaraStackGraphUtilities.h"
#include "ViewModels/Stack/NiagaraStackModuleItem.h"
#include "ViewModels/Stack/NiagaraStackViewModel.h"

#include "UObject/StructOnScope.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(CascadeNiagaraConversionContexts)

namespace CascadeConv
{
	// The conversion currently running on this thread; set by FScopedActiveConversion around ConvertSystem's emitter loop.
	static thread_local UCascadeConvSystemContext* GActiveConversion = nullptr;

	UCascadeConvSystemContext* GetActiveConversion()
	{
		return GActiveConversion;
	}

	FScopedActiveConversion::FScopedActiveConversion(UCascadeConvSystemContext* SystemContext)
		: Previous(GActiveConversion)
	{
		GActiveConversion = SystemContext;
	}

	FScopedActiveConversion::~FScopedActiveConversion()
	{
		GActiveConversion = Previous;
	}
}

namespace CascadeNiagaraConversionContextsPrivate
{
	/** A Cascade name Niagara reserves (e.g. "System") would leave the emitter on its template name, so suffix it instead. */
	FName MakeAllowedEmitterName(FName RequestedName)
	{
		const FName AllowedName = FNiagaraEditorUtilities::MakeAllowedEmitterName(RequestedName);
		if (AllowedName != RequestedName)
		{
			UE_LOGF(LogFXConverterV2, Warning, "Cascade emitter \"%ls\" can't keep its name in Niagara; converting it as \"%ls\".", *RequestedName.ToString(), *AllowedName.ToString());
		}
		return AllowedName;
	}

	/** A rename is refused when the name matches another emitter's without its number, so number it past the other handles first. */
	FName MakeUniqueAllowedEmitterName(const UNiagaraSystem& System, const FNiagaraEmitterHandle& RenamedHandle, FName RequestedName)
	{
		TSet<FName> OtherEmitterNames;
		for (const FNiagaraEmitterHandle& Handle : System.GetEmitterHandles())
		{
			if (Handle.GetId() != RenamedHandle.GetId())
			{
				OtherEmitterNames.Add(Handle.GetName());
			}
		}
		const FName SanitizedName(*FNiagaraUtilities::SanitizeNameForObjectsAndPackages(MakeAllowedEmitterName(RequestedName).ToString()));
		const FName UniqueName = FNiagaraUtilities::GetUniqueName(SanitizedName, OtherEmitterNames);
		const FName AllowedName = FNiagaraEditorUtilities::MakeAllowedEmitterName(UniqueName);
		return AllowedName == UniqueName ? UniqueName : FNiagaraUtilities::GetUniqueName(AllowedName, OtherEmitterNames);
	}

	void RenameConvertedEmitter(FNiagaraEmitterHandleViewModel& HandleViewModel, FName RequestedName)
	{
		const FNiagaraEmitterHandle* Handle = HandleViewModel.GetEmitterHandle();
		if (Handle == nullptr)
		{
			return;
		}
		const UNiagaraSystem& System = HandleViewModel.GetOwningSystemViewModel()->GetSystem();
		FName UniqueName = MakeUniqueAllowedEmitterName(System, *Handle, RequestedName);
		// Nested numbers (Foo_1, Foo_1_1) can number back onto a clash; a suffix that isn't a number can't.
		FText Reason;
		for (int32 Attempt = 1; Attempt < 100 && !HandleViewModel.VerifyNameTextChanged(FText::FromName(UniqueName), Reason); ++Attempt)
		{
			UniqueName = MakeUniqueAllowedEmitterName(System, *Handle, FName(*FString::Printf(TEXT("%s_Copy%d"), *RequestedName.ToString(), Attempt)));
		}
		HandleViewModel.SetName(UniqueName);
		if (HandleViewModel.GetName() != UniqueName)
		{
			UE_LOGF(LogFXConverterV2, Warning, "Cascade emitter \"%ls\" couldn't be named \"%ls\" in Niagara; it keeps the name \"%ls\".", *RequestedName.ToString(), *UniqueName.ToString(), *HandleViewModel.GetName().ToString());
		}
	}

	// Spawn modules that set the position outright, matched by prefix since repeated modules get an index suffix.
	bool IsSpawnPositionSetter(const FCascadeConvStackEntryAddAction& AddAction)
	{
		static const TCHAR* const SetterNames[] = { TEXT("CascadeBoneSocketLocation"), TEXT("CascadeLocationEmitterFromCpu"), TEXT("CascadeSkelSurfaceCentroid"), TEXT("EmitterInitialLocation"), TEXT("SkeletalMeshLocation") };
		if (AddAction.Mode != ECascadeConvStackEntryAddActionMode::Module || AddAction.StackEntryID.ScriptExecutionCategory != ECascadeConvScriptExecutionCategory::ParticleSpawn)
		{
			return false;
		}
		const FString ModuleName = AddAction.ModuleName.ToString();
		for (const TCHAR* SetterName : SetterNames)
		{
			if (ModuleName.StartsWith(SetterName))
			{
				return true;
			}
		}
		return false;
	}

	bool IsSetParameterOf(const FCascadeConvStackEntryAddAction& AddAction, FName ParameterName)
	{
		return AddAction.Mode == ECascadeConvStackEntryAddActionMode::SetParameter && AddAction.ClipboardFunction != nullptr && AddAction.ClipboardFunction->Inputs.Num() > 0 && AddAction.ClipboardFunction->Inputs[0]->InputName == ParameterName;
	}
}


bool UCascadeConvSystemContext::RegisterUserParameter(const FString& UserName, const FNiagaraTypeDefinition& Type, TConstArrayView<uint8> DefaultData)
{
	const FName Key(*UserName);
	if (FCascadeConvUserParam* Existing = CollectedUserParams.Find(Key))
	{
		if (Existing->Type != Type)
		{
			UE_LOGF(LogFXConverterV2, Warning, "User parameter \"%ls\" requested as both %ls and %ls; keeping the first.", *UserName, *Existing->Type.GetName(), *Type.GetName());
			return false;
		}
		return true;
	}

	FCascadeConvUserParam& Param = CollectedUserParams.Add(Key);
	Param.Type = Type;
	Param.DefaultData = DefaultData;
	return true;
}

void UCascadeConvSystemContext::LogRandomParameterUsage(UCascadeConvEmitterContext& EmitterContext)
{
	if (RandomParameterUserNames.Num() == 0)
	{
		return;
	}

	const FString Names = FString::Join(RandomParameterUserNames, TEXT(", "));
	RandomParameterUserNames.Reset();
	switch (RandomParameterMode)
	{
	case ECascadeConvRandomParameterMode::LowWithMarkerValue:
		EmitterContext.Log(FString::Printf(TEXT("Parameter distributions %s also read <Name>_Low: when a Blueprint passes Scalar Rand or Vector Rand, each evaluation picks between <Name>_Low and <Name> like Cascade. While <Name>_Low keeps its %s default it is ignored and <Name> is used. Vector Unit Rand is not reproduced."), *Names, *FString::SanitizeFloat(CascadeConv::RandomParameterUnsetLowValue)), ENiagaraMessageSeverity::Info);
		break;
	case ECascadeConvRandomParameterMode::LowWithBoolGate:
		EmitterContext.Log(FString::Printf(TEXT("Parameter distributions %s also read <Name>_Low and <Name>_UseRange: when <Name>_UseRange is true each evaluation picks between <Name>_Low and <Name> like Cascade's Scalar Rand / Vector Rand. Blueprints passing a Rand type must also set <Name>_UseRange. Vector Unit Rand is not reproduced."), *Names), ENiagaraMessageSeverity::Info);
		break;
	default:
		EmitterContext.Log(FString::Printf(TEXT("Parameter distributions %s only read <Name>. A Blueprint passing Scalar Rand or Vector Rand gets <Name> instead of a random value per particle; pick a random parameter mode in the conversion options to support it."), *Names), ENiagaraMessageSeverity::Warning);
		break;
	}
}

void UCascadeConvSystemContext::ApplyEmitterTimeCurve(UCascadeConvEmitterContext& EmitterContext)
{
	using namespace CascadeConv;

	if (!bEmitterTimeCurveUsed)
	{
		return;
	}
	bEmitterTimeCurveUsed = false;

	UCascadeConvScriptContext* ToSteps = CreateScriptContext(FCascadeConvCreateScriptContextArgs(CreateAssetData(CascadeConvPaths::DI_MultiplyFloat)));
	ToSteps->SetParameter(TEXT("A"), CreateScriptInputLinkedParameter(CascadeConvPaths::Attr_EmitterLoopedAge.ToString(), ECascadeConvScriptInputType::Float));
	ToSteps->SetParameter(TEXT("B"), CreateScriptInputFloat(1.0f / EmitterTimeSecondsPerStep));
	UCascadeConvScriptContext* ToInt = CreateScriptContext(FCascadeConvCreateScriptContextArgs(CreateAssetData(CascadeConvPaths::DI_IntFromFloat)));
	ToInt->SetParameter(TEXT("Float"), CreateScriptInputDynamic(ToSteps, ECascadeConvScriptInputType::Float));
	ToInt->SetParameter(TEXT("Conversion Mode"), CreateScriptInputEnum(CascadeConvPaths::Enum_IntegerConversionMode, TEXT("Round")));
	EmitterContext.SetParameterAfterModule(TEXT("EmitterState"), CascadeConvPaths::Attr_CascadeEmitterTime.ToString(), CreateScriptInputDynamic(ToInt, ECascadeConvScriptInputType::Int), ECascadeConvScriptExecutionCategory::EmitterUpdate);
}

void UCascadeConvSystemContext::SetKillOnDeactivate(bool bKill, bool bMixed)
{
	bSetInactiveResponseToKill = bKill;
	bWarnMixedInactiveResponse = bMixed;
}

void UCascadeConvSystemContext::ApplyKillOnDeactivate()
{
	if (!bSetInactiveResponseToKill || !SystemViewModel.IsValid())
	{
		return;
	}

	UNiagaraStackViewModel* SystemStack = SystemViewModel->GetSystemStackViewModel();
	UNiagaraStackEntry* Root = SystemStack ? SystemStack->GetRootEntry() : nullptr;
	if (Root == nullptr)
	{
		return;
	}

	// The default system's System State module (in System Update) owns the completion reaction ("Inactive Response").
	const FString SystemStatePath = TEXT("/Niagara/Modules/System/SystemState.SystemState");
	TArray<UNiagaraStackModuleItem*> ModuleItems;
	Root->GetUnfilteredChildrenOfType<UNiagaraStackModuleItem>(ModuleItems, /*bRecursive*/ true);

	UNiagaraNodeFunctionCall* SystemStateNode = nullptr;
	for (UNiagaraStackModuleItem* Item : ModuleItems)
	{
		UNiagaraNodeFunctionCall& Node = Item->GetModuleNode();
		if (Node.FunctionScript == nullptr || Node.FunctionScript->GetPathName() != SystemStatePath)
		{
			continue;
		}
		SystemStateNode = &Node;

		TArray<UNiagaraStackFunctionInput*> Inputs;
		Item->GetUnfilteredChildrenOfType<UNiagaraStackFunctionInput>(Inputs, /*bRecursive*/ true);
		for (UNiagaraStackFunctionInput* Input : Inputs)
		{
			if (!Input->GetInputParameterHandle().GetName().ToString().Contains(TEXT("Inactive Response")))
			{
				continue;
			}
			if (const UScriptStruct* ValueStruct = Input->GetInputType().GetScriptStruct())
			{
				FInstancedStruct Value(ValueStruct);
				if (FNiagaraInt32* IntValue = Value.GetMutablePtr<FNiagaraInt32>())
				{
					// The static-switch enum value is stored as an int32; ENiagaraSystemInactiveResponse: Complete=0, Kill=1.
					IntValue->Value = 1;
					Input->SetLocalValue(Value);
				}
			}
			break;
		}
		break;
	}

	if (SystemStateNode == nullptr)
	{
		UE_LOGF(LogFXConverterV2, Warning, "Could not find the System State module to set the completion reaction to Kill on deactivate.");
		return;
	}

	if (bWarnMixedInactiveResponse)
	{
		UNiagaraMessageDataText* Message = NewObject<UNiagaraMessageDataText>(System);
		Message->Init(
			FText::FromString(TEXT("Source emitters had mixed \"Kill On Deactivate\" settings. Niagara's System State has a single completion reaction; it was set to Kill, so emitters that expected Complete will also be killed on deactivate.")),
			ENiagaraMessageSeverity::Warning,
			FCascadeConvMessageTopics::ConversionEventTopicName);
		SystemViewModel->AddStackMessage(Message, SystemStateNode);
	}
}

void UCascadeConvSystemContext::SetSystemSpawnParameter(FName ParameterName, UCascadeConvScriptInput* ParameterInput)
{
	if (ParameterInput == nullptr || ParameterInput->ClipboardFunctionInput == nullptr)
	{
		return;
	}

	const TArray<FNiagaraVariable> Targets = { FNiagaraVariable(ParameterInput->TypeDefinition, ParameterName) };
	const TArray<FString> TargetDefaults = { FString() };
	UNiagaraClipboardFunction* Assignment = UNiagaraClipboardFunction::CreateAssignmentFunction(this, "SetParameter", Targets, TargetDefaults);
	ParameterInput->ClipboardFunctionInput->InputName = ParameterName;
	Assignment->Inputs.Add(ParameterInput->ClipboardFunctionInput);
	SystemSpawnAssignments.Add(Assignment);
}

void UCascadeConvSystemContext::ApplySystemSpawnParameters()
{
	// Lightweight emitters cannot read System parameters, so a system of only those has no use for them.
	if (SystemSpawnAssignments.Num() == 0 || EmitterNameToConversionContextMap.Num() == 0 || !SystemViewModel.IsValid())
	{
		return;
	}

	UNiagaraStackViewModel* SystemStack = SystemViewModel->GetSystemStackViewModel();
	UNiagaraStackEntry* Root = SystemStack ? SystemStack->GetRootEntry() : nullptr;
	TArray<UNiagaraStackItemGroup*> Groups;
	if (Root != nullptr)
	{
		Root->GetUnfilteredChildrenOfType<UNiagaraStackItemGroup>(Groups);
	}
	UNiagaraStackItemGroup* const* SpawnGroup = Groups.FindByPredicate([](const UNiagaraStackItemGroup* Group)
	{
		return Group->GetExecutionCategoryName() == UNiagaraStackEntry::FExecutionCategoryNames::System && Group->GetExecutionSubcategoryName() == UNiagaraStackEntry::FExecutionSubcategoryNames::Spawn;
	});
	if (SpawnGroup == nullptr)
	{
		UE_LOGF(LogFXConverterV2, Warning, "Could not find the System Spawn stack group to write the system's shared parameters to.");
		return;
	}

	UNiagaraClipboardContent* Content = UNiagaraClipboardContent::Create();
	Content->Functions.Append(SystemSpawnAssignments);
	FText PasteWarning;
	(*SpawnGroup)->Paste(Content, PasteWarning);
	if (!PasteWarning.IsEmpty())
	{
		UE_LOGF(LogFXConverterV2, Error, "%ls", *PasteWarning.ToString());
	}
}

///////////////////////////////////////////////////////////////////////////////////////////////////////////////////////
// CascadeConv::CreateScriptContext
///////////////////////////////////////////////////////////////////////////////////////////////////////////////////////
UCascadeConvScriptContext* CascadeConv::CreateScriptContext(const FCascadeConvCreateScriptContextArgs& Args)
{
	UCascadeConvScriptContext* ScriptContext = NewObject<UCascadeConvScriptContext>();
	if (Args.bScriptVersionSet || Args.ScriptVersion.MajorVersion != 0 || Args.ScriptVersion.MinorVersion != 0)
	{
		ScriptContext->Init(Args.ScriptAsset, Args.ScriptVersion);
	}
	else
	{
		ScriptContext->Init(Args.ScriptAsset);
	}
	return ScriptContext;
}

UCascadeConvSystemContext* CascadeConv::CreateSystemConversionContext(UNiagaraSystem* InSystem)
{
	TSharedPtr<FNiagaraSystemViewModel> SystemViewModel = MakeShared<FNiagaraSystemViewModel>();
	FNiagaraSystemViewModelOptions SystemViewModelOptions = FNiagaraSystemViewModelOptions();
	SystemViewModelOptions.bCanAutoCompile = false;
	SystemViewModelOptions.bCanSimulate = false;
	SystemViewModelOptions.EditMode = ENiagaraSystemViewModelEditMode::SystemAsset;
	SystemViewModelOptions.MessageLogGuid = InSystem->GetAssetGuid();
	SystemViewModel->Initialize(*InSystem, SystemViewModelOptions);

	UCascadeConvSystemContext* SystemConversionContext = NewObject<UCascadeConvSystemContext>();
	SystemConversionContext->Init(InSystem, SystemViewModel);
	return SystemConversionContext;
}

///////////////////////////////////////////////////////////////////////////////////////////////////////////////////////
// UCascadeConvScriptInput
///////////////////////////////////////////////////////////////////////////////////////////////////////////////////////
void UCascadeConvScriptInput::Init(UNiagaraClipboardFunctionInput* InClipboardFunctionInput, const ECascadeConvScriptInputType InInputType, const FNiagaraTypeDefinition& InTypeDefinition)
{
	ClipboardFunctionInput = InClipboardFunctionInput;
	InputType = InInputType;
	TypeDefinition = InTypeDefinition;
}

///////////////////////////////////////////////////////////////////////////////////////////////////////////////////////
// UCascadeConvScriptContext
///////////////////////////////////////////////////////////////////////////////////////////////////////////////////////
void UCascadeConvScriptContext::Init(const FAssetData& InNiagaraScriptAssetData, TOptional<FCascadeConvScriptVersion> InNiagaraScriptVersion /*= TOptional<FCascadeConvScriptVersion>()*/)
{
	Script = Cast<UNiagaraScript>(InNiagaraScriptAssetData.GetAsset());
	if (Script == nullptr)
	{
		Log("Failed to create script! AssetData path was invalid or not a UNiagaraScript!: " + InNiagaraScriptAssetData.PackagePath.ToString(), ENiagaraMessageSeverity::Error);
		return;
	}

	if (InNiagaraScriptVersion.IsSet())
	{
		bool bFoundVersion = false;
		const int32 InMajorVersion = InNiagaraScriptVersion->MajorVersion;
		const int32 InMinorVersion = InNiagaraScriptVersion->MinorVersion;
		for (const FNiagaraAssetVersion& Version : Script->GetAllAvailableVersions())
		{
			if (Version.MajorVersion == InMajorVersion && Version.MinorVersion == InMinorVersion)
			{
				ScriptVersionGuid = Version.VersionGuid;
				bFoundVersion = true;
				break;
			}
		}

		if (bFoundVersion == false)
		{
			Log(FString::Printf(TEXT("Failed to get script version! Supplied major version (%d) and minor version (%d) did not map to an available version!"), InMajorVersion, InMinorVersion), ENiagaraMessageSeverity::Error);
			return;
		}
	}
	else if (Script->IsVersioningEnabled())
	{
		// No explicit version requested: select the latest available version (the equivalent of upgrading the
		// module in-editor). This keeps the version we paste in sync with the latest source we gather inputs from
		// below — otherwise inputs would be built against the latest source but pasted onto the older exposed
		// version, silently failing to bind.
		bool bHaveLatest = false;
		FNiagaraAssetVersion LatestVersion;
		for (const FNiagaraAssetVersion& Version : Script->GetAllAvailableVersions())
		{
			if (!bHaveLatest || LatestVersion < Version)
			{
				LatestVersion = Version;
				bHaveLatest = true;
			}
		}

		if (bHaveLatest)
		{
			ScriptVersionGuid = LatestVersion.VersionGuid;
		}
	}

	// Gather the inputs to this script for validating UCascadeConvScriptInputs that are set.
	UNiagaraScriptSourceBase* ScriptSourceBase = ScriptVersionGuid.IsValid() ? Script->GetSource(ScriptVersionGuid) : Script->GetLatestSource();
	UNiagaraScriptSource* ScriptSource = Cast<UNiagaraScriptSource>(ScriptSourceBase);
	if (ScriptSource == nullptr || ScriptSource->NodeGraph == nullptr)
	{
		Log(FString::Printf(TEXT("Niagara script \"%s\" has no editor source graph; skipping input validation."), *Script->GetName()), ENiagaraMessageSeverity::Error);
		return;
	}
	UNiagaraGraph* ScriptSourceGraph = ScriptSource->NodeGraph;

	const TMap<FNiagaraVariable, FInputPinsAndOutputPins> VarToPinsMap = ScriptSourceGraph->CollectVarsToInOutPinsMap();
	for (auto It = VarToPinsMap.CreateConstIterator(); It; ++It)
	{
		if (It->Value.OutputPins.Num() > 0)
		{
			const FNiagaraVariable& Var = It->Key;
			FName NamespacelessName;
			TArray<FName> NameSpaces = FNiagaraEditorUtilities::DecomposeVariableNamespace(Var.GetName(), NamespacelessName);
			if (NameSpaces.Contains("Module"))
			{
				InputNameToTypeDefMap.Add(NamespacelessName.ToString(), Var.GetType());
			}
		}
	}

	const TArray<FNiagaraVariable> StaticSwitchVars = ScriptSourceGraph->FindStaticSwitchInputs();
	for (const FNiagaraVariable& Var : StaticSwitchVars)
	{
		InputNameToTypeDefMap.Add(FNiagaraEditorUtilities::GetNamespacelessVariableNameString(Var.GetName()), Var.GetType());
	}
}

bool UCascadeConvScriptContext::SetParameter(FString ParameterName, UCascadeConvScriptInput* ParameterInput, bool bInHasEditCondition /*= false*/, bool bInEditConditionValue /*= false*/)
{
	if (ParameterInput == nullptr)
	{
		return false;
	}
	if (ParameterInput->ClipboardFunctionInput == nullptr)
	{
		return false;
	}

	const FNiagaraTypeDefinition* InputTypeDef = InputNameToTypeDefMap.Find(ParameterName);
	if (InputTypeDef == nullptr)
	{
		Log("Failed to set parameter " + ParameterName + ": Could not find input with this name!", ENiagaraMessageSeverity::Error);
		return false;
	}

	// FNiagaraTypeDefinition equality compares the static (compile-time) flag, so a plain enum/bool input won't
	// match a TF_Static module input (e.g. DynamicMaterialParameters' "Write Parameter Index 0" switch). When the
	// two share a base type and differ only on that flag, retype the input to the module's type so it still binds.
	if (ParameterInput->TypeDefinition != *InputTypeDef && ParameterInput->TypeDefinition.IsSameBaseDefinition(*InputTypeDef))
	{
		ParameterInput->TypeDefinition = *InputTypeDef;
		ParameterInput->ClipboardFunctionInput->InputType = *InputTypeDef;
	}

	if (ParameterInput->TypeDefinition != *InputTypeDef)
	{
		Log("Failed to set parameter " + ParameterName + ": Input types did not match! \n Tried to set: " + ParameterInput->TypeDefinition.GetName() + " | Input type was: " + InputTypeDef->GetName(), ENiagaraMessageSeverity::Error);
		return false;
	}

	ParameterInput->ClipboardFunctionInput->bHasEditCondition = bInHasEditCondition;
	ParameterInput->ClipboardFunctionInput->bEditConditionValue = bInEditConditionValue;
	ParameterInput->ClipboardFunctionInput->InputName = FName(*ParameterName);
	FunctionInputs.Add(ParameterInput->ClipboardFunctionInput);
	StackMessages.Append(ParameterInput->StackMessages);
	return true;
}

void UCascadeConvScriptContext::SetModuleName(FName InModuleName)
{
	ModuleName = InModuleName.GetPlainNameString();
	if (InModuleName.GetNumber() != NAME_NO_NUMBER_INTERNAL)
	{
		ModuleName.Appendf(TEXT("%03i"), NAME_INTERNAL_TO_EXTERNAL(InModuleName.GetNumber()));
	}
}

FString UCascadeConvScriptContext::MakeModuleOutputParameter(const TCHAR* Context, const TCHAR* Parameter) const
{
	check(Context);
	check(Parameter);
	return FString::Printf(TEXT("%s.%s.%s"), Context, *ModuleName, Parameter);
}

const UNiagaraClipboardFunctionInput* UCascadeConvScriptContext::ExtractFunctionInput(const FString& InputName)
{
	const FName Name(*InputName);
	for (int32 Index = 0; Index < FunctionInputs.Num(); ++Index)
	{
		if (FunctionInputs[Index] != nullptr && FunctionInputs[Index]->InputName == Name)
		{
			const UNiagaraClipboardFunctionInput* Found = FunctionInputs[Index];
			FunctionInputs.RemoveAt(Index);
			return Found;
		}
	}
	return nullptr;
}

void UCascadeConvScriptContext::Log(FString Message, ENiagaraMessageSeverity Severity, bool bIsVerbose /*= false*/)
{
	StackMessages.Add(FCascadeConvMessage(Message, Severity, bIsVerbose));
}

///////////////////////////////////////////////////////////////////////////////////////////////////////////////////////
// UCascadeConvEmitterContext
///////////////////////////////////////////////////////////////////////////////////////////////////////////////////////
void UCascadeConvEmitterContext::Cleanup()
{
	Emitter = FVersionedNiagaraEmitter();
	EmitterHandleViewModel.Reset();
	StackEntryAddActions.Empty();
	RendererNameToStagedRendererPropertiesMap.Empty();
}


UCascadeConvScriptContext* UCascadeConvEmitterContext::AddUniqueModuleScript(FString ScriptNameString, FCascadeConvCreateScriptContextArgs CreateScriptContextArgs, ECascadeConvScriptExecutionCategory ModuleScriptExecutionCategory)
{
	const int32 InstanceIndex = NextModuleInstanceIndex(ScriptNameString);
	if ( InstanceIndex > 0 )
	{
		ScriptNameString = FString::Printf(TEXT("%s_%d"), *ScriptNameString, InstanceIndex);
	}

	return PrivateFindOrAddModuleScript(ScriptNameString, CreateScriptContextArgs, FCascadeConvStackEntryID(ModuleScriptExecutionCategory));
}

UCascadeConvScriptContext* UCascadeConvEmitterContext::FindOrAddModuleScript(FString ScriptNameString, FCascadeConvCreateScriptContextArgs CreateScriptContextArgs, ECascadeConvScriptExecutionCategory ModuleScriptExecutionCategory)
{
	return PrivateFindOrAddModuleScript(ScriptNameString, CreateScriptContextArgs, FCascadeConvStackEntryID(ModuleScriptExecutionCategory));
}

UCascadeConvScriptContext* UCascadeConvEmitterContext::FindOrAddModuleEventScript(FString ScriptNameString, FCascadeConvCreateScriptContextArgs CreateScriptContextArgs, FCascadeConvEventHandlerAddAction EventHandlerAddAction)
{
	return PrivateFindOrAddModuleScript(ScriptNameString, CreateScriptContextArgs, FCascadeConvStackEntryID(EventHandlerAddAction));
}

UCascadeConvScriptContext* UCascadeConvEmitterContext::PrivateFindOrAddModuleScript(const FString& ScriptNameString, const FCascadeConvCreateScriptContextArgs& CreateScriptContextArgs, const FCascadeConvStackEntryID& StackEntryID)
{
	const FName ScriptName = FName(ScriptNameString);
	FCascadeConvStackEntryAddAction* StackEntryAddAction = StackEntryAddActions.FindByPredicate([&ScriptName](const FCascadeConvStackEntryAddAction& AddAction) { return AddAction.Mode == ECascadeConvStackEntryAddActionMode::Module && AddAction.ModuleName == ScriptName; });
	if (StackEntryAddAction != nullptr)
	{
		return StackEntryAddAction->ScriptConversionContext;
	}

	UCascadeConvScriptContext* ScriptContext = CascadeConv::CreateScriptContext(CreateScriptContextArgs);
	ScriptContext->SetModuleName(ScriptName);
	StackEntryAddActions.Emplace(ScriptContext, StackEntryID, ScriptName);
	return ScriptContext;
}

UCascadeConvScriptContext* UCascadeConvEmitterContext::FindModuleScript(FString ScriptNameString)
{
	const FName ScriptName = FName(ScriptNameString);
	FCascadeConvStackEntryAddAction* StackEntryAddAction = StackEntryAddActions.FindByPredicate([&ScriptName](const FCascadeConvStackEntryAddAction& AddAction) { return AddAction.Mode == ECascadeConvStackEntryAddActionMode::Module && AddAction.ModuleName == ScriptName; });
	if (StackEntryAddAction != nullptr)
	{
		return StackEntryAddAction->ScriptConversionContext;
	}
	return nullptr;
}

void UCascadeConvEmitterContext::AddModuleScript(FString ScriptNameString, UCascadeConvScriptContext* ScriptConversionContext, ECascadeConvScriptExecutionCategory ModuleScriptExecutionCategory)
{
	StackEntryAddActions.Emplace(ScriptConversionContext, FCascadeConvStackEntryID(ModuleScriptExecutionCategory), FName(ScriptNameString));
}

void UCascadeConvEmitterContext::AddModuleEventScript(FString ScriptNameString, UCascadeConvScriptContext* ScriptConversionContext, FCascadeConvEventHandlerAddAction EventHandlerAddAction)
{
	StackEntryAddActions.Emplace(ScriptConversionContext, FCascadeConvStackEntryID(EventHandlerAddAction), FName(ScriptNameString));
}

void UCascadeConvEmitterContext::SetParameterDirectly(FString ParameterNameString, UCascadeConvScriptInput* ParameterInput, ECascadeConvScriptExecutionCategory SetParameterExecutionCategory)
{
	PrivateSetParameterDirectly(ParameterNameString, ParameterInput, FCascadeConvStackEntryID(SetParameterExecutionCategory));
}

void UCascadeConvEmitterContext::SetParameterDirectly(FString ParameterNameString, UCascadeConvScriptInput* ParameterInput, const FCascadeConvEventHandlerAddAction& EventHandlerAddAction)
{
	PrivateSetParameterDirectly(ParameterNameString, ParameterInput, FCascadeConvStackEntryID(EventHandlerAddAction));
}

void UCascadeConvEmitterContext::SetParameterAfterModule(FName ModuleName, FString ParameterNameString, UCascadeConvScriptInput* ParameterInput, ECascadeConvScriptExecutionCategory Category)
{
	FCascadeConvStackEntryAddAction Action;
	if (MakeSetParameterAction(ParameterNameString, ParameterInput, FCascadeConvStackEntryID(Category), Action))
	{
		Action.ModuleName = ModuleName;
		AfterModuleSetActions.Add(MoveTemp(Action));
	}
}

void UCascadeConvEmitterContext::SetParameterBeforeModule(FName ModuleName, FString ParameterNameString, UCascadeConvScriptInput* ParameterInput)
{
	FCascadeConvStackEntryAddAction Action;
	if (MakeSetParameterAction(ParameterNameString, ParameterInput, FCascadeConvStackEntryID(ECascadeConvScriptExecutionCategory::ParticleSpawn), Action))
	{
		Action.ModuleName = ModuleName;
		BeforeModuleSetActions.Add(MoveTemp(Action));
	}
}

void UCascadeConvEmitterContext::SetParameterAtEnd(FString ParameterNameString, UCascadeConvScriptInput* ParameterInput, ECascadeConvScriptExecutionCategory SetParameterExecutionCategory)
{
	FCascadeConvStackEntryAddAction Action;
	if (MakeSetParameterAction(ParameterNameString, ParameterInput, FCascadeConvStackEntryID(SetParameterExecutionCategory), Action))
	{
		AtEndSetActions.Add(MoveTemp(Action));
	}
}

void UCascadeConvEmitterContext::SetParameterAtEnd(FString ParameterNameString, UCascadeConvScriptInput* ParameterInput, const FCascadeConvEventHandlerAddAction& EventHandlerAddAction)
{
	FCascadeConvStackEntryAddAction Action;
	if (MakeSetParameterAction(ParameterNameString, ParameterInput, FCascadeConvStackEntryID(EventHandlerAddAction), Action))
	{
		AtEndSetActions.Add(MoveTemp(Action));
	}
}

bool UCascadeConvEmitterContext::HasSetParameter(FName ParameterName, ECascadeConvScriptExecutionCategory Category) const
{
	using namespace CascadeNiagaraConversionContextsPrivate;

	return StackEntryAddActions.ContainsByPredicate([ParameterName, Category](const FCascadeConvStackEntryAddAction& AddAction)
	{
		return AddAction.StackEntryID.ScriptExecutionCategory == Category && IsSetParameterOf(AddAction, ParameterName);
	});
}

void UCascadeConvEmitterContext::PrivateSetParameterDirectly(const FString& ParameterNameString, UCascadeConvScriptInput* ParameterInput, const FCascadeConvStackEntryID& StackEntryID)
{
	FCascadeConvStackEntryAddAction Action;
	if (MakeSetParameterAction(ParameterNameString, ParameterInput, StackEntryID, Action))
	{
		StackEntryAddActions.Add(MoveTemp(Action));
	}
}

bool UCascadeConvEmitterContext::MakeSetParameterAction(const FString& ParameterNameString, UCascadeConvScriptInput* ParameterInput, const FCascadeConvStackEntryID& StackEntryID, FCascadeConvStackEntryAddAction& OutAction)
{
	if (ParameterInput == nullptr || ParameterInput->ClipboardFunctionInput == nullptr)
	{
		return false;
	}

	const FName ParameterName = FName(ParameterNameString);
	const FNiagaraVariable TargetVariable = FNiagaraVariable(ParameterInput->TypeDefinition, ParameterName);
	const TArray<FNiagaraVariable> InVariables = { TargetVariable };
	const TArray<FString> InVariableDefaults = { FString() };
	UNiagaraClipboardFunction* Assignment = UNiagaraClipboardFunction::CreateAssignmentFunction(this, "SetParameter", InVariables, InVariableDefaults);
	ParameterInput->ClipboardFunctionInput->InputName = ParameterName;
	Assignment->Inputs.Add(ParameterInput->ClipboardFunctionInput);
	OutAction = FCascadeConvStackEntryAddAction(Assignment, StackEntryID);
	return true;
}

void UCascadeConvEmitterContext::AddRenderer(FString RendererNameString, UNiagaraRendererProperties* NewRendererProperties)
{
	// Make Cascade's draw order (emitter array order) explicit rather than relying on the emitter add order tiebreak.
	NewRendererProperties->SortOrderHint = SortOrderHint;
	RendererNameToStagedRendererPropertiesMap.Add(RendererNameString, NewRendererProperties);
}

UNiagaraRendererProperties* UCascadeConvEmitterContext::FindRenderer(FString RendererNameString)
{
	TObjectPtr<UNiagaraRendererProperties>* PropsPtr = RendererNameToStagedRendererPropertiesMap.Find(RendererNameString);
	return PropsPtr ? PropsPtr->Get() : nullptr;
}

TArray<UNiagaraRendererProperties*> UCascadeConvEmitterContext::GetAllRenderers()
{
	TArray<TObjectPtr<UNiagaraRendererProperties>> OutRendererProperties;
	RendererNameToStagedRendererPropertiesMap.GenerateValueArray(OutRendererProperties);
	return OutRendererProperties;
}

void UCascadeConvEmitterContext::Log(FString Message, ENiagaraMessageSeverity Severity, bool bIsVerbose /*= false*/)
{
	EmitterMessages.Add(FCascadeConvMessage(Message, Severity, bIsVerbose));
}

void UCascadeConvEmitterContext::LogWithTitle(FString Message, FString ShortDescription, ENiagaraMessageSeverity Severity, bool bIsVerbose /*= false*/)
{
	FCascadeConvMessage& NewMessage = EmitterMessages.Add_GetRef(FCascadeConvMessage(MoveTemp(Message), Severity, bIsVerbose));
	NewMessage.ShortDescription = MoveTemp(ShortDescription);
}

void UCascadeConvEmitterContext::InternalFinalizeEvents(UCascadeConvSystemContext* OwningSystemConversionContext)
{
	const TSharedRef<FNiagaraEmitterViewModel>& EmitterViewModel = EmitterHandleViewModel->GetEmitterViewModel();
	const bool bFinalizingFromSystemConversionContext = OwningSystemConversionContext != nullptr;

	for (FCascadeConvEventHandlerAddAction& EventHandlerAddAction : EventHandlerAddActions)
	{
		if (EventHandlerAddAction.Mode == ECascadeConvEventHandlerAddMode::AddEventAndEventGenerator && bFinalizingFromSystemConversionContext)
		{
			const FCascadeConvAddEventGeneratorOptions& GeneratorOptions = EventHandlerAddAction.AddEventGeneratorOptions;
			const FName& SourceEmitterName = GeneratorOptions.SourceEmitterName;
			const UParticleEmitter* SourceEmitter = GeneratorOptions.SourceEmitter.ResolveObjectPtr();
			UCascadeConvEmitterContext* SourceEmitterConversionContext = SourceEmitter != nullptr ? OwningSystemConversionContext->FindEmitterConversionContext(SourceEmitter) : OwningSystemConversionContext->FindEmitterConversionContextByName(SourceEmitterName);
			if (SourceEmitterConversionContext != nullptr)
			{
				if (FVersionedNiagaraEmitterData* SourceEmitterData = SourceEmitterConversionContext->GetEmitter()->GetLatestEmitterData())
				{
					SourceEmitterData->bRequiresPersistentIDs = true;
				}
				// One generator per script type, shared by every handler reading it; named by script so DeferredModuleOrder can place it.
				const FAssetData& GeneratorAssetData = EventHandlerAddAction.AddEventGeneratorOptions.EventGeneratorScriptAssetData;
				SourceEmitterConversionContext->FindOrAddModuleScript(GeneratorAssetData.AssetName.ToString(), FCascadeConvCreateScriptContextArgs(GeneratorAssetData), ECascadeConvScriptExecutionCategory::ParticleUpdate);
				EventHandlerAddAction.SourceEmitterID = SourceEmitterConversionContext->GetEmitterHandleId();
			}
			else
			{
				Log("Converter failed to find Emitter named: \"" + SourceEmitterName.ToString() + "\" to add event generator to.", ENiagaraMessageSeverity::Error, false);
			}
		}

		EmitterViewModel->CreateEventHandler(EventHandlerAddAction.GetEventScriptProperties());
		EmitterHandleViewModel->GetEmitterStackViewModel()->GetRootEntry()->RefreshChildren();
	}
}

void UCascadeConvEmitterContext::InternalFinalizeStackEntryAddActions()
{
	using namespace CascadeNiagaraConversionContextsPrivate;

	TSharedRef<FNiagaraSystemViewModel> OwningSystemViewModel = EmitterHandleViewModel->GetOwningSystemViewModel();
	TArray<UNiagaraStackItemGroup*> StackItemGroups;
	EmitterHandleViewModel->GetEmitterStackViewModel()->GetRootEntry()->GetUnfilteredChildrenOfType<UNiagaraStackItemGroup>(StackItemGroups);

	auto GetStackItemGroupForStackEntryID = [&StackItemGroups, this](const FCascadeConvStackEntryID& StackEntryID) -> UNiagaraStackItemGroup* const*
	{
		const ECascadeConvScriptExecutionCategory& ExecutionCategory = StackEntryID.ScriptExecutionCategory;

		if (ExecutionCategory == ECascadeConvScriptExecutionCategory::EmitterSpawn ||
			ExecutionCategory == ECascadeConvScriptExecutionCategory::EmitterUpdate ||
			ExecutionCategory == ECascadeConvScriptExecutionCategory::ParticleSpawn ||
			ExecutionCategory == ECascadeConvScriptExecutionCategory::ParticleUpdate)
		{
			FName ExecutionCategoryName;
			FName ExecutionSubcategoryName;

			switch (ExecutionCategory)
			{
			case ECascadeConvScriptExecutionCategory::EmitterSpawn:
				ExecutionCategoryName = UNiagaraStackEntry::FExecutionCategoryNames::Emitter;
				ExecutionSubcategoryName = UNiagaraStackEntry::FExecutionSubcategoryNames::Spawn;
				break;
			case ECascadeConvScriptExecutionCategory::EmitterUpdate:
				ExecutionCategoryName = UNiagaraStackEntry::FExecutionCategoryNames::Emitter;
				ExecutionSubcategoryName = UNiagaraStackEntry::FExecutionSubcategoryNames::Update;
				break;
			case ECascadeConvScriptExecutionCategory::ParticleSpawn:
				ExecutionCategoryName = UNiagaraStackEntry::FExecutionCategoryNames::Particle;
				ExecutionSubcategoryName = UNiagaraStackEntry::FExecutionSubcategoryNames::Spawn;
				break;
			case ECascadeConvScriptExecutionCategory::ParticleUpdate:
				ExecutionCategoryName = UNiagaraStackEntry::FExecutionCategoryNames::Particle;
				ExecutionSubcategoryName = UNiagaraStackEntry::FExecutionSubcategoryNames::Update;
				break;
			default:
				ensureMsgf(false, TEXT("Encountered unexpected ECascadeConvScriptExecutionCategory!"));
			}

			auto FilterStackEntryForItemGroup = [ExecutionCategoryName, ExecutionSubcategoryName](UNiagaraStackItemGroup* ItemGroup) -> bool
			{
				return ItemGroup->GetExecutionCategoryName() == ExecutionCategoryName && ItemGroup->GetExecutionSubcategoryName() == ExecutionSubcategoryName;
			};

			return StackItemGroups.FindByPredicate(FilterStackEntryForItemGroup);
		}
		else if (ExecutionCategory == ECascadeConvScriptExecutionCategory::ParticleEvent)
		{
			auto GetEventSourceEmitterId = [](const FName EventName, FVersionedNiagaraEmitter InEmitter) -> const FGuid
			{
				const FVersionedNiagaraEmitterData* EmitterData = InEmitter.GetEmitterData();
				if (EmitterData == nullptr)
				{
					return FGuid();
				}
				const FNiagaraEventScriptProperties* FoundEventProps = EmitterData->GetEventHandlers().FindByPredicate(
					[EventName](const FNiagaraEventScriptProperties& EventProps) { return EventProps.SourceEventName == EventName; });
				if (FoundEventProps != nullptr)
				{
					return FoundEventProps->SourceEmitterID;
				}
				return FGuid();
			};

			FVersionedNiagaraEmitter EmitterInstance = EmitterHandleViewModel->GetEmitterHandle()->GetInstance();
			const FGuid EventSourceEmitterId = GetEventSourceEmitterId(StackEntryID.EventName, EmitterInstance);

			auto FilterStackEntryForEventSourceEmitterId = [EventSourceEmitterId](UNiagaraStackItemGroup* ItemGroup) -> bool
			{
				const UNiagaraStackEventScriptItemGroup* EventItemGroup = Cast<const UNiagaraStackEventScriptItemGroup>(ItemGroup);
				if (EventItemGroup != nullptr)
				{
					return EventItemGroup->GetEventSourceEmitterId() == EventSourceEmitterId;
				}
				return false;
			};

			return StackItemGroups.FindByPredicate(FilterStackEntryForEventSourceEmitterId);
		}

		ensureMsgf(false, TEXT("Encountered unknown ECascadeConvScriptExecutionCategory when choosing script to add module to emitter!"));
		return nullptr;
	};

	// Batch consecutive actions that target the same stack item group with a compatible module-fixup setting into a single
	// clipboard paste. UNiagaraStackScriptItemGroup::PasteModules calls RefreshChildren once per paste regardless of how
	// many functions it contains, so batching turns the O(modules^2) per-paste stack rebuild into O(categories). Node add
	// order (and thus dependency fixup) is unchanged: PasteModules adds nodes in clipboard order against the
	// incrementally-built graph, exactly as separate pastes did.
	UNiagaraStackItemGroup* BatchGroup = nullptr;
	UNiagaraClipboardContent* BatchContent = nullptr;
	TOptional<bool> BatchFixup;
	BatchPastedModuleHandles.Reset();

	auto FlushBatch = [&OwningSystemViewModel, &BatchGroup, &BatchContent, &BatchFixup, this]()
	{
		if (BatchContent == nullptr || BatchGroup == nullptr)
		{
			BatchContent = nullptr;
			BatchGroup = nullptr;
			BatchFixup.Reset();
			return;
		}

		FText PasteWarning = FText();
		BatchGroup->Paste(BatchContent, PasteWarning);

		if (PasteWarning.IsEmpty() == false)
		{
			UE_LOGF(LogFXConverterV2, Error, "%ls", *PasteWarning.ToString());
		}

		// Per-module finalization: apply the module enabled state and push stack messages onto the actual pasted node.
		for (const TObjectPtr<UCascadeConvPastedModuleHandle>& Handle : BatchPastedModuleHandles)
		{
			if (Handle->PastedFunctionCall == nullptr)
			{
				ensureAlwaysMsgf(false, TEXT("Did not receive a function call from the niagara clipboard module paste event!"));
				continue;
			}

			if (Handle->ScriptContext->GetModuleEnabled() == false)
			{
				FNiagaraStackGraphUtilities::SetModuleIsEnabled(*Handle->PastedFunctionCall, false);
			}

			for (const FCascadeConvMessage& Message : Handle->ScriptContext->GetStackMessages())
			{
				UNiagaraMessageDataText* NewMessageDataText = NewObject<UNiagaraMessageDataText>(Handle->PastedFunctionCall);
				const FName TopicName = Message.bIsVerbose ? FCascadeConvMessageTopics::VerboseConversionEventTopicName : FCascadeConvMessageTopics::ConversionEventTopicName;
				NewMessageDataText->Init(FText::FromString(Message.Message), Message.MessageSeverity, TopicName);
				OwningSystemViewModel->AddStackMessage(NewMessageDataText, Handle->PastedFunctionCall);
			}
		}

		BatchPastedModuleHandles.Reset();
		BatchContent = nullptr;
		BatchGroup = nullptr;
		BatchFixup.Reset();
	};

	// Open (or reuse) a batch for the target group. ModuleFixup is unset for fixup-neutral set-parameter actions, or the
	// module's required fixup (false when it opts out to preserve stack order). A module whose fixup differs from the
	// batch's established value, or a change of target group, flushes the current batch first.
	auto EnsureBatch = [&BatchGroup, &BatchContent, &BatchFixup, &FlushBatch](UNiagaraStackItemGroup* Group, TOptional<bool> ModuleFixup)
	{
		const bool bGroupChanged = BatchGroup != nullptr && BatchGroup != Group;
		const bool bFixupConflict = ModuleFixup.IsSet() && BatchFixup.IsSet() && BatchFixup.GetValue() != ModuleFixup.GetValue();
		if (BatchContent != nullptr && (bGroupChanged || bFixupConflict))
		{
			FlushBatch();
		}
		if (BatchContent == nullptr)
		{
			BatchContent = UNiagaraClipboardContent::Create();
			BatchGroup = Group;
		}
		if (ModuleFixup.IsSet() && BatchFixup.IsSet() == false)
		{
			BatchFixup = ModuleFixup;
			BatchContent->bFixupPasteIndexForScriptDependenciesInStack = ModuleFixup.GetValue();
		}
	};

	auto AddSetParameterToBatch = [&GetStackItemGroupForStackEntryID, &EnsureBatch, &BatchContent](const FCascadeConvStackEntryAddAction& SetParameterAction)
	{
		if (SetParameterAction.ClipboardFunction == nullptr)
		{
			ensureMsgf(false, TEXT("FCascadeConvStackEntryAddAction with Mode SetParameter did not have valid ClipboardFunction ptr!"));
			return;
		}
		UNiagaraStackItemGroup* const* TargetStackItemGroupPtr = GetStackItemGroupForStackEntryID(SetParameterAction.StackEntryID);
		if (TargetStackItemGroupPtr == nullptr)
		{
			ensureMsgf(false, TEXT("Failed to get StackItemGroup for StackEntryAddAction!"));
			return;
		}
		// Set-parameter (assignment) functions are pasted at their exact clipboard index and ignore the fixup flag, so
		// they can join any batch targeting the same group without forcing a boundary.
		EnsureBatch(*TargetStackItemGroupPtr, TOptional<bool>());
		BatchContent->Functions.Add(SetParameterAction.ClipboardFunction);
	};

	auto AddModuleToBatch = [&GetStackItemGroupForStackEntryID, &EnsureBatch, &BatchContent, this](const FCascadeConvStackEntryAddAction& AddModuleAction)
	{
		UCascadeConvScriptContext* ScriptConversionContext = AddModuleAction.ScriptConversionContext;
		if (ScriptConversionContext == nullptr)
		{
			ensureMsgf(false, TEXT("FCascadeConvStackEntryAddAction with Mode Module did not have valid ScriptConversionContext ptr!"));
			return;
		}
		UNiagaraStackItemGroup* const* TargetStackItemGroupPtr = GetStackItemGroupForStackEntryID(AddModuleAction.StackEntryID);
		if (TargetStackItemGroupPtr == nullptr)
		{
			ensureMsgf(false, TEXT("Failed to get StackItemGroup for StackEntryAddAction!"));
			return;
		}

		// Dependency fixup normally positions pasted modules correctly; a chained same-type module opts out to keep the
		// authored order. The flag is per clipboard paste, so a differing fixup starts a new batch (via EnsureBatch).
		const bool bFixup = ScriptConversionContext->ShouldPreserveStackOrder() == false;
		EnsureBatch(*TargetStackItemGroupPtr, bFixup);

		UNiagaraClipboardFunction* ClipboardFunction = UNiagaraClipboardFunction::CreateScriptFunction(BatchContent, "Function", ScriptConversionContext->GetScript(), ScriptConversionContext->GetScriptVersionGuid());
		ClipboardFunction->Inputs = ScriptConversionContext->GetClipboardFunctionInputs();
		BatchContent->Functions.Add(ClipboardFunction);

		UCascadeConvPastedModuleHandle* Handle = NewObject<UCascadeConvPastedModuleHandle>();
		Handle->ScriptContext = ScriptConversionContext;
		ClipboardFunction->OnPastedFunctionCallNodeDelegate.BindDynamic(Handle, &UCascadeConvPastedModuleHandle::SetPastedFunctionCall);
		BatchPastedModuleHandles.Add(Handle);
	};

	// Niagara "consumer" modules read accumulated particle attributes (velocity, mesh rotation rate, position) rather
	// than inline values, so they must sit below every Set node that builds those attributes. Apply set-parameter and
	// module actions in their original Cascade order to preserve authored ordering (e.g. a position offset stays where
	// Cascade had it), then apply these consumers last so they land at the bottom of their category.
	//
	// The consumers also depend on each other, so they are pasted in this fixed order (fixup is off for them, so paste
	// order IS stack/execution order, top to bottom) rather than Cascade authored order:
	//   Collision computes the collision response into velocity/advection and requires (PostDependency) SolveForcesAndVelocity
	//   immediately after it; SolveForcesAndVelocity then integrates that into the final velocity/position; SolveOrbit layers a
	//   render-space orbit offset onto the solved (un-orbited) position; UpdateMeshOrientation orients from the final velocity;
	//   MeshCameraFacingOptionToNiagara then writes the camera-facing orientation the mesh renderer binds to; SourceMovement is
	//   Cascade's FinalUpdate and must run last; GenerateLocationEvent sends the position after it. CascadeEventWriteSpawn follows CascadeEventReceive so spawn events carry the final
	//   spawn position. Names must match the FindOrAddModuleScript names exactly.
	static const TArray<FName> DeferredModuleOrder = {
		FName(TEXT("Collision")),
		FName(TEXT("SolveForcesAndVelocity")),
		FName(TEXT("SolveOrbit")),
		FName(TEXT("UpdateMeshOrientation")),
		FName(TEXT("MeshCameraFacingOptionToNiagara")),
		FName(TEXT("SourceMovement")),
		FName(TEXT("GenerateLocationEvent")),
		FName(TEXT("GenerateDeathEvent")),
		FName(TEXT("CascadeEventWrite")),
		FName(TEXT("CascadeEventReceive")),
		FName(TEXT("CascadeEventWriteSpawn")),
	};

	// Cascade seeds a received event's position before any spawn module runs, so a module that sets the position outright
	// replaces it. The receive adds the event offset, so it goes above the first such module rather than at the bottom.
	const FName EventReceiveName(TEXT("CascadeEventReceive"));
	const FCascadeConvStackEntryAddAction* EventReceiveAction = StackEntryAddActions.FindByPredicate([&EventReceiveName](const FCascadeConvStackEntryAddAction& AddAction)
	{
		return AddAction.Mode == ECascadeConvStackEntryAddActionMode::Module && AddAction.ModuleName == EventReceiveName;
	});
	const bool bPlaceEventReceiveEarly = EventReceiveAction != nullptr && StackEntryAddActions.ContainsByPredicate([](const FCascadeConvStackEntryAddAction& AddAction)
	{
		return IsSpawnPositionSetter(AddAction);
	});
	bool bEventReceivePlaced = false;

	// A death-event handler's records: Keeps starts above the first spawn position setter, Pre and the Keeps update wrap each.
	const FCascadeConvStackEntryAddAction* PreSetterAction = StackEntryAddActions.FindByPredicate([](const FCascadeConvStackEntryAddAction& AddAction)
	{
		return IsSetParameterOf(AddAction, CascadeConvPaths::Attr_CascadeEventPreSetterPosition);
	});
	const FCascadeConvStackEntryAddAction* KeepsInitAction = StackEntryAddActions.FindByPredicate([](const FCascadeConvStackEntryAddAction& AddAction)
	{
		return IsSetParameterOf(AddAction, CascadeConvPaths::Attr_CascadeEventKeepsPosition);
	});
	const int32 KeepsUpdateIndex = StackEntryAddActions.FindLastByPredicate([](const FCascadeConvStackEntryAddAction& AddAction)
	{
		return IsSetParameterOf(AddAction, CascadeConvPaths::Attr_CascadeEventKeepsPosition);
	});
	const FCascadeConvStackEntryAddAction* KeepsUpdateAction = KeepsUpdateIndex != INDEX_NONE && &StackEntryAddActions[KeepsUpdateIndex] != KeepsInitAction ? &StackEntryAddActions[KeepsUpdateIndex] : nullptr;
	bool bKeepsInitPlaced = false;
	int32 NumSettersWrapped = 0;
	const TFunction<void(const FCascadeConvStackEntryAddAction&)> AddSetParameterCopyToBatch =[&AddSetParameterToBatch, &NumSettersWrapped](const FCascadeConvStackEntryAddAction& SetParameterAction)
	{
		if (NumSettersWrapped == 0)
		{
			AddSetParameterToBatch(SetParameterAction);
			return;
		}
		FCascadeConvStackEntryAddAction Copy = SetParameterAction;
		Copy.ClipboardFunction = DuplicateObject<UNiagaraClipboardFunction>(SetParameterAction.ClipboardFunction, SetParameterAction.ClipboardFunction->GetOuter());
		AddSetParameterToBatch(Copy);
	};

	TArray<FCascadeConvStackEntryAddAction*> DeferredModuleActions;
	for (FCascadeConvStackEntryAddAction& AddAction : StackEntryAddActions)
	{
		if (&AddAction == PreSetterAction || &AddAction == KeepsInitAction || &AddAction == KeepsUpdateAction)
		{
			continue;
		}

		if (AddAction.Mode == ECascadeConvStackEntryAddActionMode::SetParameter)
		{
			AddSetParameterToBatch(AddAction);
		}
		else if (AddAction.Mode == ECascadeConvStackEntryAddActionMode::Module)
		{
			const bool bSpawnPositionSetter = IsSpawnPositionSetter(AddAction);
			if (bPlaceEventReceiveEarly && (&AddAction == EventReceiveAction || bSpawnPositionSetter))
			{
				if (!bEventReceivePlaced)
				{
					EventReceiveAction->ScriptConversionContext->SetPreserveStackOrder(true);
					AddModuleToBatch(*EventReceiveAction);
					bEventReceivePlaced = true;
				}
				if (&AddAction == EventReceiveAction)
				{
					continue;
				}
			}

			const bool bWrapSetter = bSpawnPositionSetter && KeepsInitAction != nullptr && PreSetterAction != nullptr && KeepsUpdateAction != nullptr;
			if (bWrapSetter)
			{
				if (!bKeepsInitPlaced)
				{
					AddSetParameterToBatch(*KeepsInitAction);
					bKeepsInitPlaced = true;
				}
				AddSetParameterCopyToBatch(*PreSetterAction);
			}

			if (DeferredModuleOrder.Contains(AddAction.ModuleName))
			{
				DeferredModuleActions.Add(&AddAction);
			}
			else
			{
				for (const FCascadeConvStackEntryAddAction& BeforeAction : BeforeModuleSetActions)
				{
					if (BeforeAction.ModuleName == AddAction.ModuleName)
					{
						AddSetParameterToBatch(BeforeAction);
					}
				}
				AddModuleToBatch(AddAction);
				for (const FCascadeConvStackEntryAddAction& AfterAction : AfterModuleSetActions)
				{
					if (AfterAction.ModuleName == AddAction.ModuleName)
					{
						AddSetParameterToBatch(AfterAction);
					}
				}
			}

			if (bWrapSetter)
			{
				AddSetParameterCopyToBatch(*KeepsUpdateAction);
				++NumSettersWrapped;
			}
		}
	}
	// Without a setter (e.g. a skipped Location Emitter) the event position always applies.
	if (KeepsInitAction != nullptr && !bKeepsInitPlaced)
	{
		AddSetParameterToBatch(*KeepsInitAction);
	}
	// Flush before the deferred consumers so they always land below the modules/sets applied above.
	FlushBatch();

	// Deferred consumers append at the bottom without dependency fixup. Paste them in the fixed DeferredModuleOrder (not
	// Cascade authored order) so their inter-dependencies hold, while still sitting below the Set nodes that feed them.
	for (const FName& DeferredName : DeferredModuleOrder)
	{
		for (FCascadeConvStackEntryAddAction* DeferredAction : DeferredModuleActions)
		{
			if (DeferredAction->ModuleName == DeferredName)
			{
				DeferredAction->ScriptConversionContext->SetPreserveStackOrder(true);
				AddModuleToBatch(*DeferredAction);
			}
		}
	}
	for (const FCascadeConvStackEntryAddAction& AtEndAction : AtEndSetActions)
	{
		AddSetParameterToBatch(AtEndAction);
	}
	FlushBatch();

	UNiagaraStackItemGroup* const* RendererStackItemGroupPtr = StackItemGroups.FindByPredicate([](const UNiagaraStackItemGroup* EmitterItemGroup)
	{
		return EmitterItemGroup->GetExecutionCategoryName() == UNiagaraStackEntry::FExecutionCategoryNames::Render
			&& EmitterItemGroup->GetExecutionSubcategoryName() == UNiagaraStackEntry::FExecutionSubcategoryNames::Render;
	});

	if (ensureMsgf(RendererStackItemGroupPtr != nullptr, TEXT("Failed to find renderer stack items group for Emitter!")))
	{
		for (auto It = RendererNameToStagedRendererPropertiesMap.CreateIterator(); It; ++It)
		{
			UNiagaraRendererProperties* NewRendererProperties = It.Value();

			UNiagaraClipboardContent* ClipboardContent = UNiagaraClipboardContent::Create();
			ClipboardContent->Renderers.Add(UNiagaraClipboardRenderer::CreateRenderer(ClipboardContent, NewRendererProperties));

			FText PasteWarning = FText();
			UNiagaraStackItemGroup* RendererStackItemGroup = *RendererStackItemGroupPtr;
			RendererStackItemGroup->Paste(ClipboardContent, PasteWarning);
			if (PasteWarning.IsEmpty() == false)
			{
				UE_LOGF(LogFXConverterV2, Warning, "%ls", *PasteWarning.ToString());
			}
		}
	}

	for (FCascadeConvMessage& Message : EmitterMessages)
	{
		UNiagaraMessageDataText* NewMessageDataText = NewObject<UNiagaraMessageDataText>(Emitter.Emitter);
		const FName TopicName = Message.bIsVerbose ? FCascadeConvMessageTopics::VerboseConversionEventTopicName : FCascadeConvMessageTopics::ConversionEventTopicName;
		if (Message.ShortDescription.IsEmpty())
		{
			NewMessageDataText->Init(FText::FromString(Message.Message), Message.MessageSeverity, TopicName);
		}
		else
		{
			// Short description becomes the stack row title so the warning reads clearly even when collapsed.
			NewMessageDataText->Init(FText::FromString(Message.Message), FText::FromString(Message.ShortDescription), Message.MessageSeverity, TopicName);
		}
		EmitterHandleViewModel->AddMessage(NewMessageDataText);
	}
}

FGuid UCascadeConvEmitterContext::GetEmitterHandleId() const
{
	return EmitterHandleViewModel->GetId();
}

void UCascadeConvEmitterContext::SetViewModelEnabled(bool bInEnabled)
{
	if (EmitterHandleViewModel.IsValid())
	{
		// Don't recompile per toggle — SetIsEnabled(bRecompileIfChanged=true) triggers a full-system RequestCompile each
		// call, and we disable/re-enable every emitter around the build. The system is compiled once at the end instead.
		EmitterHandleViewModel->SetIsEnabled(bInEnabled, /*bRequestRecompile*/ false);
	}
}

void UCascadeConvEmitterContext::SetDetailBitMask(int32 BitMask)
{
	FVersionedNiagaraEmitterData* VersionedEmitterData = Emitter.GetEmitterData();
	if (!VersionedEmitterData)
	{
		return;
	}

	if (BitMask == PDM_DefaultValue)
	{
		return;
	}

	const UNiagaraSettings* NiagaraSettings = GetDefault<UNiagaraSettings>();
	const static UEnum* CascadeDetailModeEnum = StaticEnum<EParticleDetailMode>();

	for (int32 i = 0; i < int32(EParticleDetailMode::PDM_MAX); ++i)
	{
		if ((BitMask & (1 << i)) != 0)
		{
			continue;
		}

		const FText CascadeDetailText = CascadeDetailModeEnum->GetDisplayNameTextByValue(i);
		const int32 NiagaraBitIndex = NiagaraSettings->QualityLevels.IndexOfByPredicate([&CascadeDetailText](const FText& Value) { return Value.EqualTo(CascadeDetailText); });
		if (NiagaraBitIndex == INDEX_NONE)
		{
			UE_LOGF(LogFXConverterV2, Error, "Failed to find Niagara quality level for \"%ls\", this will be ignored!", *CascadeDetailText.ToString());
			continue;
		}

		// Clear the resolved Niagara quality-level bit, not the Cascade enum index i — the two index spaces are matched by
		// display name above and are not assumed identical.
		VersionedEmitterData->Platforms.QualityLevelMask &= ~(1 << NiagaraBitIndex);
	}
}

void UCascadeConvEmitterContext::SetPreAllocationCount(int32 Count)
{
	FVersionedNiagaraEmitterData* VersionedEmitterData = Emitter.GetEmitterData();
	if (!VersionedEmitterData)
	{
		return;
	}

	VersionedEmitterData->AllocationMode = EParticleAllocationMode::ManualEstimate;
	VersionedEmitterData->PreAllocationCount = Count;
}

int32 UCascadeConvEmitterContext::SetQualityLevelSpawnRateScale(float Scale)
{
	FVersionedNiagaraEmitterData* VersionedEmitterData = Emitter.GetEmitterData();
	return VersionedEmitterData != nullptr ? CascadeConv::Utils::AddQualityLevelSpawnCountScale(VersionedEmitterData->ScalabilityOverrides, Scale) : 0;
}

void UCascadeConvEmitterContext::AddEventHandler(FCascadeConvEventHandlerAddAction EventHandlerAddAction)
{
	EventHandlerAddActions.Add(EventHandlerAddAction);
}

void UCascadeConvEmitterContext::SetRendererBinding(UNiagaraRendererProperties* InRendererProperties, FName BindingName, FName VariableToBindName, ENiagaraRendererSourceDataMode SourceDataMode)
{
	FProperty* ObjectProp = InRendererProperties->GetClass()->FindPropertyByName(BindingName);
	if (!ObjectProp)
	{
		UE_LOGF(LogFXConverterV2, Error, "Tried to set renderer binding \"%ls\" but the property could not be found!", *BindingName.ToString());
		return;
	}

	FStructProperty* ObjectStructProp = CastField<FStructProperty>(ObjectProp);
	if (!ObjectStructProp || !ObjectStructProp->Struct)
	{
		UE_LOGF(LogFXConverterV2, Error, "Tried to set renderer binding \"%ls\" but the property was not a valid struct property!", *BindingName.ToString());
		return;
	}

	if (!ObjectStructProp->Struct->IsChildOf(FNiagaraVariableAttributeBinding::StaticStruct()))
	{
		UE_LOGF(LogFXConverterV2, Error, "Tried to set renderer binding \"%ls\" but the ustruct of the property was not a child of FNiagaraVariableAttributeBinding!", *BindingName.ToString());
		return;
	}

	FNiagaraVariableAttributeBinding* AttributeBinding = ObjectStructProp->ContainerPtrToValuePtr<FNiagaraVariableAttributeBinding>(InRendererProperties);
	if (!AttributeBinding)
	{
		UE_LOGF(LogFXConverterV2, Error, "Tried to set renderer binding \"%ls\" but failed to get the container to value ptr of the struct property!", *BindingName.ToString());
		return;
	}

	AttributeBinding->SetValue(VariableToBindName, Emitter.ToBase(), SourceDataMode);
}

///////////////////////////////////////////////////////////////////////////////////////////////////////////////////////
// UCascadeConvSystemContext
///////////////////////////////////////////////////////////////////////////////////////////////////////////////////////
void UCascadeConvSystemContext::Cleanup()
{
	for (auto EmitterConversionContextIt(EmitterNameToConversionContextMap.CreateIterator()); EmitterConversionContextIt; ++EmitterConversionContextIt)
	{
		EmitterConversionContextIt.Value()->Cleanup();
	}

	System = nullptr;
	SystemViewModel.Reset();
}

UCascadeConvEmitterContext* UCascadeConvSystemContext::AddEmptyEmitter(FString NewEmitterNameString, const UParticleEmitter* CascadeEmitter)
{
	return AddTemplateEmitter(NewEmitterNameString, TEXT("/Niagara/DefaultAssets/Templates/CascadeConversion/CompletelyEmpty"), CascadeEmitter);
}

UCascadeConvEmitterContext* UCascadeConvSystemContext::AddTemplateEmitter(FString NewEmitterNameString, FString Template, const UParticleEmitter* CascadeEmitter)
{
	using namespace CascadeNiagaraConversionContextsPrivate;

	const FName RequestedName = FNiagaraEditorUtilities::GetUniqueObjectName(System, UNiagaraEmitter::StaticClass(), NewEmitterNameString);
	UNiagaraEmitter* NewEmitter = CastChecked<UNiagaraEmitter>(StaticLoadObject(UNiagaraEmitter::StaticClass(), nullptr, *Template));

	const TSharedPtr<FNiagaraEmitterHandleViewModel>& NewEmitterHandleViewModel = SystemViewModel->AddEmitter(*NewEmitter, NewEmitter->GetExposedVersion().VersionGuid);
	RenameConvertedEmitter(*NewEmitterHandleViewModel, RequestedName);
	const FName NewEmitterName = NewEmitterHandleViewModel->GetName();

	UCascadeConvEmitterContext* EmitterConversionContext = NewObject<UCascadeConvEmitterContext>();
	EmitterConversionContext->Init(NewEmitterHandleViewModel->GetEmitterHandle()->GetInstance(), NewEmitterHandleViewModel);
	EmitterNameToConversionContextMap.Add(NewEmitterName, EmitterConversionContext);
	// Event sources look emitters up by their Cascade name; the first emitter keeps a duplicated one.
	CascadeToEmitterName.FindOrAdd(FName(*NewEmitterNameString), NewEmitterName);
	if (CascadeEmitter != nullptr)
	{
		CascadeEmitterToEmitterName.Add(CascadeEmitter, NewEmitterName);
	}
	return EmitterConversionContext;
}

UNiagaraStatelessEmitter* UCascadeConvSystemContext::AddStatelessEmitter(FString NewEmitterNameString, bool bEnabled, const UParticleEmitter* CascadeEmitter)
{
	const TSharedPtr<FNiagaraEmitterHandleViewModel> NewEmitterHandleViewModel = SystemViewModel->AddStatelessEmitter();
	if (!NewEmitterHandleViewModel.IsValid())
	{
		return nullptr;
	}

	CascadeNiagaraConversionContextsPrivate::RenameConvertedEmitter(*NewEmitterHandleViewModel, FName(NewEmitterNameString));
	NewEmitterHandleViewModel->SetIsEnabled(bEnabled, /*bRequestRecompile*/ false);
	// Registered so a source naming this emitter resolves to it (no stateful context) rather than another emitter's Niagara name.
	CascadeToEmitterName.FindOrAdd(FName(NewEmitterNameString), NewEmitterHandleViewModel->GetName());
	if (CascadeEmitter != nullptr)
	{
		CascadeEmitterToEmitterName.Add(CascadeEmitter, NewEmitterHandleViewModel->GetName());
	}

	FNiagaraEmitterHandle* EmitterHandle = NewEmitterHandleViewModel->GetEmitterHandle();
	UNiagaraStatelessEmitter* StatelessEmitter = EmitterHandle ? EmitterHandle->GetStatelessEmitter() : nullptr;
	if (StatelessEmitter != nullptr)
	{
		// Keep the emitter's own unique name in step with the (possibly de-duplicated) handle name.
		StatelessEmitter->SetUniqueEmitterName(NewEmitterHandleViewModel->GetName().ToString());
	}
	return StatelessEmitter;
}

void UCascadeConvSystemContext::LogStatelessEmitterMessage(const UNiagaraStatelessEmitter* StatelessEmitter, const FString& EmitterName, const FString& Message, ENiagaraMessageSeverity Severity)
{
	const FName TopicName = FCascadeConvMessageTopics::ConversionEventTopicName;
	UNiagaraMessageDataText* PersistentMessage = NewObject<UNiagaraMessageDataText>(System);
	PersistentMessage->Init(FText::FromString(FString::Printf(TEXT("Emitter '%s': %s"), *EmitterName, *Message)), Severity, TopicName);
	SystemViewModel->AddMessage(PersistentMessage);

	const FGuid MessageLogGuid = System->GetAssetGuid();
	if (MessageLogGuid.IsValid())
	{
		FGenerateNiagaraMessageInfo GenerateInfo;
		GenerateInfo.SetAssociatedObjectKeys({ FObjectKey(StatelessEmitter) });
		FNiagaraMessageManager::Get()->AddMessage(PersistentMessage->GenerateNiagaraMessage(GenerateInfo), MessageLogGuid);
	}
}

void UCascadeConvSystemContext::SetWarmupTime(float InWarmupTime)
{
	System->SetWarmupTime(InWarmupTime);
}

void UCascadeConvSystemContext::SetWarmupTickDelta(float InWarmupTickDelta)
{
	System->SetWarmupTickDelta(InWarmupTickDelta);
}

void UCascadeConvSystemContext::Finalize()
{
	using namespace CascadeConv;

	// Before any stack entry is applied, as their data interface inputs are copied then.
	ResolveSourceEmitterBindings();

	for (const TPair<TObjectKey<UParticleEmitter>, FCascadeEventGenerators>& Generator : CascadeEventGenerators)
	{
		const UParticleEmitter* SourceEmitter = Generator.Key.ResolveObjectPtr();
		UCascadeConvEmitterContext* SourceContext = FindEmitterConversionContext(SourceEmitter);
		if (SourceContext == nullptr)
		{
			const FString SourceName = SourceEmitter != nullptr ? SourceEmitter->EmitterName.ToString() : FString();
			UE_LOGF(LogFXConverterV2, Warning, "Emitter \"%ls\" generates Cascade events but was not converted to a stateful emitter; its receivers get none.", *SourceName);
			continue;
		}

		const FCascadeEventGenerators& Events = Generator.Value;
		if (Events.DeathEvents.Num() > 0)
		{
			UNiagaraDataInterfaceCascadeEvents* EventsDI = NewObject<UNiagaraDataInterfaceCascadeEvents>();
			EventsDI->GeneratedEvents = Events.DeathEvents;
			EventsDI->GeneratedEventType = ECascadeEventType::Death;
			EventsDI->EventFrequencies = Events.DeathFrequencies;
			UCascadeConvScriptContext* WriteScript = SourceContext->FindOrAddModuleScript(TEXT("CascadeEventWrite"), FCascadeConvCreateScriptContextArgs(CreateAssetData(CascadeConvPaths::Script_CascadeEventWrite)), ECascadeConvScriptExecutionCategory::ParticleUpdate);
			WriteScript->SetParameter(TEXT("Events"), CreateScriptInputDI(EventsDI));
		}

		// Burst events ride on the spawn writer, which gives their interface its instance data and owning emitter.
		if (Events.SpawnEvents.Num() > 0 || Events.BurstEvents.Num() > 0)
		{
			UNiagaraDataInterfaceCascadeEvents* EventsDI = NewObject<UNiagaraDataInterfaceCascadeEvents>();
			EventsDI->GeneratedEvents = Events.SpawnEvents;
			EventsDI->GeneratedEventType = ECascadeEventType::Spawn;
			EventsDI->EventFrequencies = Events.SpawnFrequencies;
			EventsDI->GeneratedBurstEvents = Events.BurstEvents;
			EventsDI->BurstEventFrequencies = Events.BurstFrequencies;
			UCascadeConvScriptContext* WriteScript = SourceContext->FindOrAddModuleScript(TEXT("CascadeEventWriteSpawn"), FCascadeConvCreateScriptContextArgs(CreateAssetData(CascadeConvPaths::Script_CascadeEventWriteSpawn)), ECascadeConvScriptExecutionCategory::ParticleSpawn);
			WriteScript->SetParameter(TEXT("Events"), CreateScriptInputDI(EventsDI));
		}
	}

	// Resolve events before stack entries, as events may add stack categories for the stack entries.
	for (auto EmitterConversionContextIt(EmitterNameToConversionContextMap.CreateIterator()); EmitterConversionContextIt; ++EmitterConversionContextIt)
	{
		EmitterConversionContextIt.Value()->InternalFinalizeEvents(this);
	}
	SystemViewModel->GetSystemStackViewModel()->GetRootEntry()->RefreshChildren();

	// Disable emitters while their stacks are built: per-module graph work (rapid-iteration parameter cleanup, override
	// pins, traversal caching) is far cheaper on a disabled emitter. Restore the intended enabled state afterwards; the
	// system compiles once at the end. Also skip building UI-only stack sections (module outputs) that are never shown
	// on this throwaway conversion view model.
	SystemViewModel->SetDeferModelUpdates(true);
	for (auto EmitterConversionContextIt(EmitterNameToConversionContextMap.CreateIterator()); EmitterConversionContextIt; ++EmitterConversionContextIt)
	{
		EmitterConversionContextIt.Value()->SetViewModelEnabled(false);
	}

	for (auto EmitterConversionContextIt(EmitterNameToConversionContextMap.CreateIterator()); EmitterConversionContextIt; ++EmitterConversionContextIt)
	{
		EmitterConversionContextIt.Value()->InternalFinalizeStackEntryAddActions();
	}

	for (auto EmitterConversionContextIt(EmitterNameToConversionContextMap.CreateIterator()); EmitterConversionContextIt; ++EmitterConversionContextIt)
	{
		EmitterConversionContextIt.Value()->SetViewModelEnabled(EmitterConversionContextIt.Value()->GetEnabled());
	}
	SystemViewModel->SetDeferModelUpdates(false);

	// Expose the User.* parameters gathered from Cascade parameter distributions, with their defaults, before compiling.
	auto& ExposedParams = System->GetExposedParameters();
	for (const TPair<FName, FCascadeConvUserParam>& Pair : CollectedUserParams)
	{
		const FNiagaraVariable Var(Pair.Value.Type, Pair.Key);
		ExposedParams.AddParameter(Var, /*bInitialize*/ true);
		if (Pair.Value.DefaultData.Num() > 0 && Pair.Value.DefaultData.Num() == Var.GetSizeInBytes())
		{
			ExposedParams.SetParameterData(Pair.Value.DefaultData.GetData(), Var);
		}
	}

	// System-state completion reaction (Cascade bKillOnDeactivate); edits the System State module + warns on mixed mode.
	ApplyKillOnDeactivate();
	ApplySystemSpawnParameters();

	// Emitter data only resolves scalability overrides (e.g. quality level spawn scale) on load or property edit.
	System->UpdateScalability();
	System->RequestCompile(false);
}

UCascadeConvEmitterContext* UCascadeConvSystemContext::FindEmitterConversionContextByName(const FName& EmitterName)
{
	// Callers pass Cascade names, and every converted emitter registers its own, so there is no fallback to Niagara names.
	const FName* ConvertedName = CascadeToEmitterName.Find(EmitterName);
	TObjectPtr<UCascadeConvEmitterContext>* FoundContext = ConvertedName ? EmitterNameToConversionContextMap.Find(*ConvertedName) : nullptr;
	return FoundContext ? FoundContext->Get() : nullptr;
}

void UCascadeConvSystemContext::AddCascadeEventGenerator(const UParticleEmitter* CascadeEmitter, const FParticleEvent_GenerateInfo& Info)
{
	FCascadeEventGenerators& Events = CascadeEventGenerators.FindOrAdd(CascadeEmitter);
	TMap<FName, int32>* Frequencies = nullptr;
	switch (Info.Type)
	{
	case EPET_Death:
		Events.DeathEvents.AddUnique(Info.CustomName);
		Frequencies = &Events.DeathFrequencies;
		break;
	case EPET_Spawn:
		Events.SpawnEvents.AddUnique(Info.CustomName);
		Frequencies = &Events.SpawnFrequencies;
		break;
	case EPET_Burst:
		Events.BurstEvents.AddUnique(Info.CustomName);
		Frequencies = &Events.BurstFrequencies;
		break;
	default:
		return;
	}

	if (Info.Frequency > 1)
	{
		Frequencies->Add(Info.CustomName, Info.Frequency);
	}
}

UCascadeConvEmitterContext* UCascadeConvSystemContext::FindEmitterConversionContext(const UParticleEmitter* CascadeEmitter)
{
	const FName* ConvertedName = CascadeEmitterToEmitterName.Find(CascadeEmitter);
	TObjectPtr<UCascadeConvEmitterContext>* FoundContext = ConvertedName ? EmitterNameToConversionContextMap.Find(*ConvertedName) : nullptr;
	return FoundContext ? FoundContext->Get() : nullptr;
}

void UCascadeConvSystemContext::BindSourceEmitterName(UCascadeConvScriptInput* DataInterfaceInput, const UParticleEmitter* SourceEmitter)
{
	if (DataInterfaceInput != nullptr && SourceEmitter != nullptr)
	{
		SourceEmitterBindingInputs.Add(DataInterfaceInput);
		SourceEmitterBindingSources.Add(SourceEmitter);
	}
}

void UCascadeConvSystemContext::ResolveSourceEmitterBindings()
{
	check(SourceEmitterBindingInputs.Num() == SourceEmitterBindingSources.Num());
	for (int32 BindingIndex = 0; BindingIndex < SourceEmitterBindingInputs.Num(); ++BindingIndex)
	{
		const UCascadeConvScriptInput* Input = SourceEmitterBindingInputs[BindingIndex];
		const TObjectKey<UParticleEmitter> SourceKey = SourceEmitterBindingSources[BindingIndex];
		const UParticleEmitter* SourceEmitter = SourceKey.ResolveObjectPtr();
		UNiagaraDataInterface* DataInterface = Input != nullptr && Input->ClipboardFunctionInput != nullptr ? Input->ClipboardFunctionInput->Data.Get() : nullptr;
		const FName* ConvertedName = CascadeEmitterToEmitterName.Find(SourceKey);
		if (DataInterface == nullptr || SourceEmitter == nullptr || ConvertedName == nullptr)
		{
			continue;
		}

		if (UNiagaraDataInterfaceParticleRead* ParticleRead = Cast<UNiagaraDataInterfaceParticleRead>(DataInterface))
		{
			ParticleRead->EmitterBinding.EmitterName = *ConvertedName;
		}
		else if (UNiagaraDataInterfaceCascadeEmitterParticles* EmitterParticles = Cast<UNiagaraDataInterfaceCascadeEmitterParticles>(DataInterface))
		{
			EmitterParticles->SourceEmitter = *ConvertedName;
			// Only stateful CPU emitters hold particles it can read.
			if (FindEmitterConversionContext(SourceEmitter) == nullptr)
			{
				UE_LOGF(LogFXConverterV2, Warning, "Location Emitter source \"%ls\" converted to a Lightweight emitter, whose particles a GPU reader can't read; its readers stay where earlier modules put them.", *SourceEmitter->EmitterName.ToString());
			}
		}
	}
	SourceEmitterBindingInputs.Reset();
	SourceEmitterBindingSources.Reset();
}
