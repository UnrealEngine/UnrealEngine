// Copyright Epic Games, Inc. All Rights Reserved.

#include "Misc/AutomationTest.h"

#if WITH_DEV_AUTOMATION_TESTS

#include "Editor.h"
#include "EdGraph/EdGraphPin.h"
#include "EdGraph/EdGraph.h"
#include "Engine/Texture.h"
#include "IPythonScriptPlugin.h"
#include "Materials/MaterialInterface.h"
#include "Misc/ScopeExit.h"
#include "NiagaraEditorTestUtilities.h"
#include "NiagaraEditorUtilities.h"
#include "NiagaraDataInterfaceTexture.h"
#include "NiagaraEmitter.h"
#include "NiagaraMeshRendererProperties.h"
#include "NiagaraNodeAssignment.h"
#include "NiagaraNodeInput.h"
#include "NiagaraNodeOutput.h"
#include "NiagaraNodeParameterMapGet.h"
#include "NiagaraNodeParameterMapSet.h"
#include "NiagaraParameterPanelTypes.h"
#include "AssetOperations/NiagaraParameterReferenceUtilities.h"
#include "NiagaraScript.h"
#include "NiagaraScriptSource.h"
#include "NiagaraScriptVariable.h"
#include "NiagaraSpriteRendererProperties.h"
#include "NiagaraSystem.h"
#include "Stateless/NiagaraStatelessEmitter.h"
#include "Stateless/NiagaraStatelessSpawnInfo.h"
#include "Stateless/Expressions/NiagaraStatelessExpressionFloat.h"
#include "Subsystems/AssetEditorSubsystem.h"
#include "Toolkits/NiagaraSystemToolkit.h"
#include "UObject/StrongObjectPtr.h"
#include "ViewModels/NiagaraEmitterHandleViewModel.h"
#include "ViewModels/NiagaraParameterPanelViewModel.h"
#include "ViewModels/NiagaraSystemSelectionViewModel.h"
#include "ViewModels/NiagaraSystemViewModel.h"
#include "ViewModels/NiagaraSystemEditorDocumentsViewModel.h"
#include "ViewModels/NiagaraScratchPadViewModel.h"
#include "ViewModels/NiagaraScratchPadScriptViewModel.h"
#include "ViewModels/Stack/NiagaraParameterHandle.h"
#include "ViewModels/Stack/NiagaraStackGraphUtilities.h"
#include "ViewModels/Stack/NiagaraStackViewModel.h"

namespace NiagaraParameterReferenceTests
{
	bool RecordExpectedReadReferences(FAutomationTestBase& Test, UEdGraphPin& Read, TArray<FNiagaraGraphParameterReference>& OutReferences)
	{
		UNiagaraNodeParameterMapGet* GetNode = Cast<UNiagaraNodeParameterMapGet>(Read.GetOwningNode());
		if (!Test.TestNotNull(TEXT("Linked read belongs to a parameter map get node"), GetNode))
		{
			return false;
		}
		UEdGraphPin* DefaultPin = GetNode->GetDefaultPin(&Read);
		if (!Test.TestNotNull(TEXT("Linked read has a default-value pin"), DefaultPin))
		{
			return false;
		}
		// An unwritten parameter contributes its default-value write as well as its read.
		OutReferences.Emplace(Read.PersistentGuid, GetNode);
		OutReferences.Emplace(DefaultPin->PersistentGuid, GetNode);
		return true;
	}

	UNiagaraDataInterfaceTexture* AddTextureInterface(FAutomationTestBase& Test, UNiagaraGraph& Graph, FName Name, const FNiagaraVariable& Parameter)
	{
		FGraphNodeCreator<UNiagaraNodeInput> Creator(Graph);
		UNiagaraNodeInput* Input = Creator.CreateNode();
		FNiagaraEditorUtilities::InitializeParameterInputNode(*Input, FNiagaraTypeDefinition(UNiagaraDataInterfaceTexture::StaticClass()), &Graph, Name);
		Creator.Finalize();
		UNiagaraDataInterfaceTexture* DataInterface = Cast<UNiagaraDataInterfaceTexture>(Input->GetDataInterface());
		if (Test.TestNotNull(TEXT("Parameter input creates its texture data interface"), DataInterface))
		{
			DataInterface->TextureUserParameter.Parameter = Parameter;
		}
		return DataInterface;
	}

	UEdGraphPin* AddLinkedRead(
		FAutomationTestBase& Test,
		UNiagaraGraph& Graph,
		ENiagaraScriptUsage Usage,
		const FNiagaraVariable& WriteParameter,
		const FNiagaraVariable& ReadParameter,
		UNiagaraNodeAssignment*& OutAssignment)
	{
		UNiagaraNodeOutput* Output = Graph.FindOutputNode(Usage);
		if (!Test.TestNotNull(TEXT("Graph has the requested output"), Output))
		{
			return nullptr;
		}

		OutAssignment = FNiagaraStackGraphUtilities::AddParameterModuleToStack({ WriteParameter }, *Output, INDEX_NONE, { TEXT("0.0") });
		if (!Test.TestNotNull(TEXT("Native authoring creates an assignment"), OutAssignment))
		{
			return nullptr;
		}

		const FNiagaraParameterHandle ModuleInput(FName(*(FString(TEXT("Module.")) + WriteParameter.GetName().ToString())));
		const FNiagaraParameterHandle AliasedInput = FNiagaraParameterHandle::CreateAliasedModuleParameterHandle(ModuleInput, OutAssignment);
		UEdGraphPin& OverridePin = FNiagaraStackGraphUtilities::GetOrCreateStackFunctionInputOverridePin(*OutAssignment, AliasedInput, ReadParameter.GetType(), FGuid(), FGuid());
		FNiagaraStackGraphUtilities::SetLinkedParameterValueForFunctionInput(OverridePin, ReadParameter, { ReadParameter });
		return FNiagaraStackGraphUtilities::GetLinkedValueHandleForFunctionInput(OverridePin);
	}

	struct FFixture
	{
		bool Initialize(FAutomationTestBase& Test, const FNiagaraVariable& ReadParameter)
		{
			Emitter.Reset(FNiagaraEditorTestUtilities::CreateEmptyTestEmitter());
			UNiagaraScriptSource* Source = Cast<UNiagaraScriptSource>(Emitter->GetLatestEmitterData()->GraphSource);
			if (!Test.TestNotNull(TEXT("Emitter has a script source"), Source))
			{
				return false;
			}

			Graph = Source->NodeGraph;
			ReadPin = AddLinkedRead(Test, *Graph, ENiagaraScriptUsage::ParticleUpdateScript, WriteParameter, ReadParameter, Assignment);
			return Test.TestNotNull(TEXT("Native authoring creates a linked read"), ReadPin);
		}

		TStrongObjectPtr<UNiagaraEmitter> Emitter;
		UNiagaraGraph* Graph = nullptr;
		UNiagaraNodeAssignment* Assignment = nullptr;
		UEdGraphPin* ReadPin = nullptr;
		const FNiagaraVariable WriteParameter{ FNiagaraTypeDefinition::GetFloatDef(), FName("Particles.ReferenceResult") };
	};
}

IMPLEMENT_COMPLEX_AUTOMATION_TEST(FNiagaraNativeParameterReferencesTest, "System.Plugins.Niagara.Editor.ParameterReferences.NativeQueries", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

void FNiagaraNativeParameterReferencesTest::GetTests(TArray<FString>& OutNames, TArray<FString>& OutCommands) const
{
	for (const TCHAR* Namespace : { TEXT("User"), TEXT("Emitter"), TEXT("System"), TEXT("Particles") })
	{
		OutNames.Add(Namespace);
		OutCommands.Add(Namespace);
	}
}

bool FNiagaraNativeParameterReferencesTest::RunTest(const FString& Parameters)
{
	using namespace NiagaraParameterReferenceTests;
	using UE::Niagara::AssetOperations::Parameters::GetGraphParameterReferences;
	const FNiagaraVariable Parameter(FNiagaraTypeDefinition::GetFloatDef(), FName(*(Parameters + TEXT(".ReferenceSource"))));
	FFixture Fixture;
	if (!Fixture.Initialize(*this, Parameter))
	{
		return false;
	}

	const FVersionedNiagaraEmitter Emitter(Fixture.Emitter.Get(), Fixture.Emitter->GetExposedVersion().VersionGuid);
	const TArray<FNiagaraGraphParameterReference> Reads = GetGraphParameterReferences(Emitter, Parameter);
	const FNiagaraGraphParameterReference ExpectedRead(Fixture.ReadPin->PersistentGuid, Fixture.ReadPin->GetOwningNode());
	TestTrue(TEXT("Query returns the authored read pin and node"), Reads.Contains(ExpectedRead));
	const TArray<FNiagaraGraphParameterReference> Writes = GetGraphParameterReferences(Emitter, Fixture.WriteParameter);
	TestTrue(TEXT("Query returns assignment write references"), Writes.ContainsByPredicate([](const FNiagaraGraphParameterReference& Reference)
	{
		return Reference.Key.IsValid() && Cast<UNiagaraNodeParameterMapSet>(Reference.Value.Get()) != nullptr;
	}));
	TestTrue(TEXT("A different type with the same name does not match"), GetGraphParameterReferences(Emitter, FNiagaraVariable(FNiagaraTypeDefinition::GetIntDef(), Parameter.GetName())).IsEmpty());
	TestTrue(TEXT("A different name does not match"), GetGraphParameterReferences(Emitter, FNiagaraVariable(Parameter.GetType(), FName("User.Unreferenced"))).IsEmpty());
	TStrongObjectPtr<UNiagaraEmitter> UnrelatedEmitter(FNiagaraEditorTestUtilities::CreateEmptyTestEmitter());
	TestTrue(TEXT("References in another emitter are not discovered"), GetGraphParameterReferences(FVersionedNiagaraEmitter(UnrelatedEmitter.Get(), UnrelatedEmitter->GetExposedVersion().VersionGuid), Parameter).IsEmpty());
	const FVersionedNiagaraScript Script(Emitter.GetEmitterData()->UpdateScriptProps.Script);
	TestTrue(TEXT("Script asset query returns the authored read"), GetGraphParameterReferences(Script, Parameter).Contains(ExpectedRead));

	FNiagaraStackGraphUtilities::SetModuleIsEnabled(*Fixture.Assignment, false);
	TestTrue(TEXT("Disabled assignment inputs are excluded"), GetGraphParameterReferences(Emitter, Parameter).IsEmpty());
	return !HasAnyErrors();
}

IMPLEMENT_COMPLEX_AUTOMATION_TEST(FNiagaraParameterReferenceEditorTest, "System.Plugins.Niagara.Editor.ParameterReferences.Editor", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

void FNiagaraParameterReferenceEditorTest::GetTests(TArray<FString>& OutNames, TArray<FString>& OutCommands) const
{
	OutNames.Add(TEXT("ParameterPanel"));
	OutCommands.Add(TEXT("ParameterPanel"));
	OutNames.Add(TEXT("Rename"));
	OutCommands.Add(TEXT("Rename"));
	OutNames.Add(TEXT("EmitterAsset"));
	OutCommands.Add(TEXT("EmitterAsset"));
	OutNames.Add(TEXT("EmitterMerge"));
	OutCommands.Add(TEXT("EmitterMerge"));
}

bool FNiagaraParameterReferenceEditorTest::RunTest(const FString& Parameters)
{
	using namespace NiagaraParameterReferenceTests;
	const FNiagaraVariable Parameter(FNiagaraTypeDefinition::GetFloatDef(), FName("User.ReferenceSource"));
	FFixture Fixture;
	if (!Fixture.Initialize(*this, Parameter))
	{
		return false;
	}

	TStrongObjectPtr<UNiagaraSystem> System(FNiagaraEditorTestUtilities::CreateTestSystemForEmitter(Fixture.Emitter.Get()));
	System->GetExposedParameters().AddParameter(Parameter);
	const FNiagaraVariable UnrelatedParameter(Parameter.GetType(), FName("User.Unrelated"));
	System->GetExposedParameters().AddParameter(UnrelatedParameter);
	FNiagaraSystemViewModelOptions Options;
	Options.bCanAutoCompile = false;
	Options.bCanSimulate = false;
	Options.bCompileForEdit = false;
	if (Parameters == TEXT("EmitterAsset") || Parameters == TEXT("EmitterMerge"))
	{
		Options.EditMode = Parameters == TEXT("EmitterAsset") ? ENiagaraSystemViewModelEditMode::EmitterAsset : ENiagaraSystemViewModelEditMode::EmitterDuringMerge;
	}
	TSharedRef<FNiagaraSystemViewModel> Model = MakeShared<FNiagaraSystemViewModel>();
	Model->Initialize(*System, Options);
	TSharedRef<FNiagaraSystemToolkitParameterPanelViewModel> Panel = MakeShared<FNiagaraSystemToolkitParameterPanelViewModel>(Model);
	Panel->Init({});
	ON_SCOPE_EXIT
	{
		System->KillAllActiveCompilations();
		Panel->Cleanup();
		Model->Cleanup();
	};

	if (Options.EditMode != ENiagaraSystemViewModelEditMode::SystemAsset)
	{
		UNiagaraScriptSource* SystemSource = Cast<UNiagaraScriptSource>(System->GetSystemSpawnScript()->GetLatestSource());
		if (!TestNotNull(TEXT("Placeholder system has a script source"), SystemSource))
		{
			return false;
		}

		UNiagaraNodeAssignment* SystemAssignment = nullptr;
		UEdGraphPin* SystemRead = AddLinkedRead(*this, *SystemSource->NodeGraph, ENiagaraScriptUsage::SystemSpawnScript, FNiagaraVariable(Parameter.GetType(), FName("System.ReferenceResult")), Parameter, SystemAssignment);
		if (!TestNotNull(TEXT("Placeholder system has a reference to exclude"), SystemRead))
		{
			return false;
		}

		const TArray<FNiagaraGraphParameterReference> References = Model->GetGraphParameterReferences(Parameter, ENiagaraGetGraphParameterReferencesMode::AllGraphs);
		TestFalse(TEXT("Emitter asset query includes the edited emitter"), References.IsEmpty());
		TestFalse(TEXT("Emitter asset query excludes placeholder system references"), References.Contains(FNiagaraGraphParameterReference(SystemRead->PersistentGuid, SystemRead->GetOwningNode())));
		TestEqual(TEXT("Emitter editing does not depend on selection"), Model->GetGraphParameterReferences(Parameter, ENiagaraGetGraphParameterReferencesMode::SelectedGraphs), Model->GetGraphParameterReferences(Parameter, ENiagaraGetGraphParameterReferencesMode::AllGraphs));
		return !HasAnyErrors();
	}

	FNiagaraParameterPanelItem Item;
	Item.ScriptVariable = FNiagaraEditorUtilities::UserParameters::GetScriptVariableForUserParameter(Parameter, *System);
	if (!TestNotNull(TEXT("Parameter has editor metadata"), Item.ScriptVariable))
	{
		return false;
	}

	TestFalse(TEXT("Panel finds references across all graphs"), Panel->GetGraphParameterReferencesForItem(Item).IsEmpty());
	Model->GetSelectionViewModel()->UpdateSelectedEntries({}, {}, true);
	Item.bExternallyReferenced = true;
	TestTrue(TEXT("Selected scope excludes an unselected emitter"), Panel->GetGraphParameterReferencesForItem(Item).IsEmpty());
	Model->GetSelectionViewModel()->UpdateSelectedEntries({ Model->GetEmitterHandleViewModels()[0]->GetEmitterStackViewModel()->GetRootEntry() }, {}, true);
	TestFalse(TEXT("Selected scope includes the selected emitter"), Panel->GetGraphParameterReferencesForItem(Item).IsEmpty());
	if (Parameters == TEXT("ParameterPanel"))
	{
		return !HasAnyErrors();
	}

	Item.bExternallyReferenced = false;
	const FNiagaraVariable Renamed(Parameter.GetType(), FName("User.RenamedSource"));
	Panel->RenameParameter(Item, Renamed.GetName());
	TestTrue(TEXT("Panel rename updates exposed membership"), System->GetExposedParameters().IndexOf(Renamed) != INDEX_NONE);
	TestTrue(TEXT("Panel rename removes the old graph references"), Model->GetGraphParameterReferences(Parameter, ENiagaraGetGraphParameterReferencesMode::AllGraphs).IsEmpty());
	TestFalse(TEXT("Panel rename preserves connected references under the new name"), Model->GetGraphParameterReferences(Renamed, ENiagaraGetGraphParameterReferencesMode::AllGraphs).IsEmpty());
	TestTrue(TEXT("Panel rename preserves unrelated parameters"), System->GetExposedParameters().IndexOf(UnrelatedParameter) != INDEX_NONE);
	System->WaitForCompilationComplete(false, false);
	TestTrue(TEXT("Undo panel rename succeeds"), GEditor->UndoTransaction());
	TestTrue(TEXT("Undo restores the original parameter"), System->GetExposedParameters().IndexOf(Parameter) != INDEX_NONE);
	TestFalse(TEXT("Undo restores the original references"), Model->GetGraphParameterReferences(Parameter, ENiagaraGetGraphParameterReferencesMode::AllGraphs).IsEmpty());
	TestTrue(TEXT("Redo panel rename succeeds"), GEditor->RedoTransaction());
	TestTrue(TEXT("Redo restores renamed membership"), System->GetExposedParameters().IndexOf(Renamed) != INDEX_NONE);
	TestFalse(TEXT("Redo restores renamed references"), Model->GetGraphParameterReferences(Renamed, ENiagaraGetGraphParameterReferencesMode::AllGraphs).IsEmpty());
	return !HasAnyErrors();
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FNiagaraSystemParameterReferenceScopeTest, "System.Plugins.Niagara.Editor.ParameterReferences.SystemScope", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FNiagaraSystemParameterReferenceScopeTest::RunTest(const FString& Parameters)
{
	using namespace NiagaraParameterReferenceTests;
	using UE::Niagara::AssetOperations::Parameters::GetGraphParameterReferences;
	const FNiagaraVariable Parameter(FNiagaraTypeDefinition::GetFloatDef(), FName("User.ReferenceSource"));
	FFixture Fixture;
	if (!Fixture.Initialize(*this, Parameter))
	{
		return false;
	}

	TStrongObjectPtr<UNiagaraSystem> System(FNiagaraEditorTestUtilities::CreateTestSystemForEmitter(Fixture.Emitter.Get()));
	ON_SCOPE_EXIT
	{
		System->KillAllActiveCompilations();
	};
	const FGuid FirstId = System->GetEmitterHandle(0).GetId();
	const FGuid SecondId = FNiagaraEditorUtilities::AddEmitterToSystem(*System, *Fixture.Emitter, Fixture.Emitter->GetExposedVersion().VersionGuid);
	FNiagaraScriptScope EmitterScope;
	EmitterScope.SetIncludeSystemScripts(false);
	EmitterScope.SetEmitterHandleIds(TArray<FGuid>{ FirstId });
	const TArray<FNiagaraGraphParameterReference> First = GetGraphParameterReferences(*System, Parameter, EmitterScope);
	EmitterScope.SetEmitterHandleIds(TArray<FGuid>{ SecondId });
	const TArray<FNiagaraGraphParameterReference> Second = GetGraphParameterReferences(*System, Parameter, EmitterScope);
	if (!TestFalse(TEXT("First emitter has references"), First.IsEmpty()) || !TestFalse(TEXT("Second emitter has references"), Second.IsEmpty()))
	{
		return false;
	}

	TestNotEqual(TEXT("Emitter references have distinct owners"), First[0].Value.Get(), Second[0].Value.Get());
	TArray<FNiagaraGraphParameterReference> Expected = First;
	Expected.Append(Second);
	EmitterScope.SetEmitterHandleIds(TArray<FGuid>{ SecondId, FirstId, SecondId });
	TestEqual(TEXT("GUID order and duplicates do not change asset traversal order"), GetGraphParameterReferences(*System, Parameter, EmitterScope), Expected);
	EmitterScope.SetEmitterHandleIds({});
	TestEqual(TEXT("Empty GUID filter includes all emitters"), GetGraphParameterReferences(*System, Parameter, EmitterScope), Expected);
	TestEqual(TEXT("Default scope includes all emitter references"), GetGraphParameterReferences(*System, Parameter), Expected);
	EmitterScope.SetEmitterHandleIds(TArray<FGuid>{ FGuid::NewGuid() });
	TestTrue(TEXT("Unknown GUIDs do not select another emitter"), GetGraphParameterReferences(*System, Parameter, EmitterScope).IsEmpty());
	FNiagaraScriptScope SystemScope;
	SystemScope.SetIncludeEmitterScripts(false);
	TestTrue(TEXT("System-only scope does not traverse into emitters"), GetGraphParameterReferences(*System, Parameter, SystemScope).IsEmpty());

	UNiagaraScriptSource* Source = Cast<UNiagaraScriptSource>(System->GetSystemSpawnScript()->GetLatestSource());
	if (!TestNotNull(TEXT("System has a script source"), Source))
	{
		return false;
	}

	UNiagaraNodeAssignment* SystemAssignment = nullptr;
	UEdGraphPin* SystemReadPin = AddLinkedRead(*this, *Source->NodeGraph, ENiagaraScriptUsage::SystemSpawnScript, FNiagaraVariable(Parameter.GetType(), FName("System.ReferenceResult")), Parameter, SystemAssignment);
	if (!TestNotNull(TEXT("System has a connected reference"), SystemReadPin))
	{
		return false;
	}

	const TArray<FNiagaraGraphParameterReference> SystemOnly = GetGraphParameterReferences(*System, Parameter, SystemScope);
	TestTrue(TEXT("System-only scope finds the system read"), SystemOnly.Contains(FNiagaraGraphParameterReference(SystemReadPin->PersistentGuid, SystemReadPin->GetOwningNode())));
	Expected = SystemOnly;
	Expected.Append(First);
	FNiagaraScriptScope SelectedScope;
	SelectedScope.SetEmitterHandleIds(TArray<FGuid>{ FirstId });
	TestEqual(TEXT("System references precede selected emitter references"), GetGraphParameterReferences(*System, Parameter, SelectedScope), Expected);
	Expected.Append(Second);
	TestEqual(TEXT("Default scope includes system scripts and all emitters"), GetGraphParameterReferences(*System, Parameter), Expected);
	SelectedScope.SetIncludeSystemScripts(false);
	TestEqual(TEXT("Emitter-only scope excludes system references"), GetGraphParameterReferences(*System, Parameter, SelectedScope), First);
	SelectedScope.SetIncludeEmitterScripts(false);
	TestTrue(TEXT("Disabling both categories excludes all references"), GetGraphParameterReferences(*System, Parameter, SelectedScope).IsEmpty());
	SystemScope.SetEmitterHandleIds(TArray<FGuid>{ FirstId });
	TestEqual(TEXT("Emitter GUIDs do not override disabled emitter scripts"), GetGraphParameterReferences(*System, Parameter, SystemScope), SystemOnly);
	const FGuid LightweightId = FNiagaraEditorUtilities::AddEmitterToSystem(*System, *Fixture.Emitter, Fixture.Emitter->GetExposedVersion().VersionGuid);
	FNiagaraEmitterHandle& LightweightHandle = System->GetEmitterHandle(System->GetNumEmitters() - 1);
	TestFalse(TEXT("Lightweight fixture starts with sidecar graph references"), GetGraphParameterReferences(LightweightHandle.GetInstance(), Parameter).IsEmpty());
	LightweightHandle.SetStatelessEmitter(NewObject<UNiagaraStatelessEmitter>(System.Get()));
	LightweightHandle.SetEmitterMode(*System, ENiagaraEmitterMode::Stateless);
	EmitterScope.SetEmitterHandleIds(TArray<FGuid>{ LightweightId });
	TestTrue(TEXT("Lightweight handles do not expose standard sidecar graphs"), GetGraphParameterReferences(*System, Parameter, EmitterScope).IsEmpty());
	return !HasAnyErrors();
}

IMPLEMENT_COMPLEX_AUTOMATION_TEST(FNiagaraMixedParameterBindingsTest, "System.Plugins.Niagara.Editor.ParameterReferences.MixedBindings", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

void FNiagaraMixedParameterBindingsTest::GetTests(TArray<FString>& OutNames, TArray<FString>& OutCommands) const
{
	for (const TCHAR* Case : { TEXT("Lookup"), TEXT("RenameScalar"), TEXT("RenameTexture"), TEXT("RenameMaterial"), TEXT("RenameMaterialAttribute") })
	{
		OutNames.Add(Case);
		OutCommands.Add(Case);
	}
}

bool FNiagaraMixedParameterBindingsTest::RunTest(const FString& Parameters)
{
	using namespace NiagaraParameterReferenceTests;
	using UE::Niagara::AssetOperations::Parameters::GetGraphParameterReferences;
	const FNiagaraVariable Scalar(FNiagaraTypeDefinition::GetFloatDef(), FName("User.MixedScalar"));
	const FNiagaraVariable Texture(FNiagaraTypeDefinition(UTexture::StaticClass()), FName("User.MixedTexture"));
	const FNiagaraVariable Material(FNiagaraTypeDefinition(UMaterialInterface::StaticClass()), FName("User.MixedMaterial"));
	const FNiagaraVariable MaterialAttribute(Scalar.GetType(), FName("User.MaterialAttribute"));
	const FNiagaraVariable UnrelatedTexture(Texture.GetType(), FName("User.OtherTexture"));
	const FNiagaraVariable UnrelatedMaterial(Material.GetType(), FName("User.OtherMaterial"));
	TStrongObjectPtr<UNiagaraEmitter> SourceEmitter(FNiagaraEditorTestUtilities::CreateEmptyTestEmitter());
	TStrongObjectPtr<UNiagaraSystem> System(FNiagaraEditorTestUtilities::CreateTestSystemForEmitter(SourceEmitter.Get()));
	TSharedPtr<FNiagaraSystemViewModel> Model;
	TSharedPtr<FNiagaraSystemToolkitParameterPanelViewModel> Panel;
	ON_SCOPE_EXIT
	{
		System->KillAllActiveCompilations();
		if (Panel.IsValid())
		{
			Panel->Cleanup();
		}
		if (Model.IsValid())
		{
			Model->Cleanup();
		}
	};
	FNiagaraEditorUtilities::AddEmitterToSystem(*System, *SourceEmitter, SourceEmitter->GetExposedVersion().VersionGuid);
	TestTrue(TEXT("The initial system has no scalar graph references"), GetGraphParameterReferences(*System, Scalar).IsEmpty());
	for (const FNiagaraVariable& Parameter : { Scalar, Texture, Material, MaterialAttribute, UnrelatedTexture, UnrelatedMaterial })
	{
		System->GetExposedParameters().AddParameter(Parameter);
	}

	UNiagaraScriptSource* SystemSource = Cast<UNiagaraScriptSource>(System->GetSystemSpawnScript()->GetLatestSource());
	if (!TestNotNull(TEXT("System has a graph source"), SystemSource))
	{
		return false;
	}
	TArray<UNiagaraDataInterfaceTexture*> TextureInterfaces;
	UNiagaraDataInterfaceTexture* SystemTexture = AddTextureInterface(*this, *SystemSource->NodeGraph, FName("Local.SystemTexture"), Texture);
	UNiagaraDataInterfaceTexture* OtherTexture = AddTextureInterface(*this, *SystemSource->NodeGraph, FName("Local.OtherTexture"), UnrelatedTexture);
	if (SystemTexture == nullptr || OtherTexture == nullptr)
	{
		return false;
	}
	TextureInterfaces.Add(SystemTexture);
	TArray<FNiagaraGraphParameterReference> SystemReads;
	for (ENiagaraScriptUsage Usage : { ENiagaraScriptUsage::SystemSpawnScript, ENiagaraScriptUsage::SystemUpdateScript })
	{
		UNiagaraNodeAssignment* Assignment = nullptr;
		UEdGraphPin* Read = AddLinkedRead(*this, *SystemSource->NodeGraph, Usage, FNiagaraVariable(Scalar.GetType(), FName("System.MixedResult")), Scalar, Assignment);
		if (Read == nullptr)
		{
			return false;
		}
		if (!RecordExpectedReadReferences(*this, *Read, SystemReads))
		{
			return false;
		}
	}
	TestEqual(TEXT("Adding system stages exposes their read and default-value pins"), GetGraphParameterReferences(*System, Scalar).Num(), SystemReads.Num());

	TArray<UNiagaraSpriteRendererProperties*> Sprites;
	TArray<UNiagaraMeshRendererProperties*> Meshes;
	TArray<TArray<FNiagaraGraphParameterReference>> EmitterReads;
	for (const FNiagaraEmitterHandle& Handle : System->GetEmitterHandles())
	{
		const FVersionedNiagaraEmitter Emitter = Handle.GetInstance();
		UNiagaraScriptSource* Source = Cast<UNiagaraScriptSource>(Emitter.GetEmitterData()->GraphSource);
		if (!TestNotNull(TEXT("Emitter has a graph source"), Source))
		{
			return false;
		}
		UNiagaraDataInterfaceTexture* DataInterface = AddTextureInterface(*this, *Source->NodeGraph, FName("Local.EmitterTexture"), Texture);
		if (DataInterface == nullptr)
		{
			return false;
		}
		TextureInterfaces.Add(DataInterface);
		TArray<FNiagaraGraphParameterReference>& Reads = EmitterReads.AddDefaulted_GetRef();
		for (ENiagaraScriptUsage Usage : { ENiagaraScriptUsage::EmitterSpawnScript, ENiagaraScriptUsage::EmitterUpdateScript, ENiagaraScriptUsage::ParticleSpawnScript, ENiagaraScriptUsage::ParticleUpdateScript })
		{
			const FName Destination = UNiagaraScript::IsParticleScript(Usage) ? FName("Particles.MixedResult") : FName("Emitter.MixedResult");
			UNiagaraNodeAssignment* Assignment = nullptr;
			UEdGraphPin* Read = AddLinkedRead(*this, *Source->NodeGraph, Usage, FNiagaraVariable(Scalar.GetType(), Destination), Scalar, Assignment);
			if (Read == nullptr)
			{
				return false;
			}
			if (!RecordExpectedReadReferences(*this, *Read, Reads))
			{
				return false;
			}
		}
		TestEqual(TEXT("Each emitter adds its stage read and default-value references"), GetGraphParameterReferences(*System, Scalar).Num(), SystemReads.Num() + EmitterReads.Num() * Reads.Num());
		UNiagaraSpriteRendererProperties* Sprite = NewObject<UNiagaraSpriteRendererProperties>(Emitter.Emitter, NAME_None, RF_Transactional);
		Sprite->NormalizedAgeBinding.SetValue(Scalar.GetName(), Emitter.ToBase(), Sprite->GetCurrentSourceMode());
		Sprite->MaterialUserParamBinding.Parameter = Material;
		Emitter.Emitter->AddRenderer(Sprite, Emitter.Version);
		Sprites.Add(Sprite);
		UNiagaraMeshRendererProperties* Mesh = NewObject<UNiagaraMeshRendererProperties>(Emitter.Emitter, NAME_None, RF_Transactional);
		Mesh->bOverrideMaterials = true;
		Mesh->OverrideMaterials.SetNum(3);
		Mesh->OverrideMaterials[1].UserParamBinding.Parameter = Material;
		Mesh->OverrideMaterials[2].UserParamBinding.Parameter = UnrelatedMaterial;
		FNiagaraMaterialAttributeBinding& MaterialBinding = Mesh->MaterialParameters.AttributeBindings.AddDefaulted_GetRef();
		MaterialBinding.MaterialParameterName = FName("ScalarValue");
		MaterialBinding.NiagaraVariable = MaterialAttribute;
		MaterialBinding.CacheValues(Emitter.Emitter);
		Emitter.Emitter->AddRenderer(Mesh, Emitter.Version);
		Meshes.Add(Mesh);
	}
	FNiagaraSystemViewModelOptions Options;
	Options.bCanAutoCompile = false;
	Options.bCanSimulate = false;
	Options.bCompileForEdit = false;
	Model = MakeShared<FNiagaraSystemViewModel>();
	Model->Initialize(*System, Options);
	Panel = MakeShared<FNiagaraSystemToolkitParameterPanelViewModel>(Model.ToSharedRef());
	Panel->Init({});
	Model->GetSelectionViewModel()->UpdateSelectedEntries({ Model->GetEmitterHandleViewModels()[0]->GetEmitterStackViewModel()->GetRootEntry() }, {}, true);
	System->WaitForCompilationComplete(false, false);

	if (Parameters == TEXT("Lookup"))
	{
		const TArray<FNiagaraGraphParameterReference> All = GetGraphParameterReferences(*System, Scalar);
		TArray<FNiagaraGraphParameterReference> Expected = SystemReads;
		Expected.Append(EmitterReads[0]);
		Expected.Append(EmitterReads[1]);
		TestEqual(TEXT("All authored stage read and default-value pins are found exactly once"), All.Num(), Expected.Num());
		for (const FNiagaraGraphParameterReference& Read : Expected)
		{
			TestTrue(TEXT("Native discovery finds each authored stage read"), All.Contains(Read));
		}
		const TArray<FNiagaraGraphParameterReference> Selected = Model->GetGraphParameterReferences(Scalar, ENiagaraGetGraphParameterReferencesMode::SelectedGraphs);
		TestEqual(TEXT("Selected scope contains one emitter plus both system stages"), Selected.Num(), SystemReads.Num() + EmitterReads[0].Num());
		for (const FNiagaraGraphParameterReference& Read : EmitterReads[1])
		{
			TestFalse(TEXT("Selected scope excludes every unselected emitter stage"), Selected.Contains(Read));
		}
		FNiagaraEditorUtilities::FNiagaraActionScopeConfig Scope;
		const TArray<FNiagaraEditorUtilities::UserParameters::FUserParameterBindingInfo> TextureBindings = FNiagaraEditorUtilities::UserParameters::GetUserParameterBindingsForUserParameter(Model.ToSharedRef(), Texture, Scope);
		TestEqual(TEXT("Texture bindings include system and both emitter data interfaces"), TextureBindings.Num(), TextureInterfaces.Num());
		for (UNiagaraDataInterfaceTexture* DataInterface : TextureInterfaces)
		{
			TestTrue(TEXT("Discovery identifies the exact data interface binding and owner"), TextureBindings.ContainsByPredicate([DataInterface](const FNiagaraEditorUtilities::UserParameters::FUserParameterBindingInfo& Binding)
			{
				return Binding.Owner == DataInterface && Binding.Binding == &DataInterface->TextureUserParameter;
			}));
		}
		TestEqual(TEXT("Material bindings include sprite properties and nested mesh material slots"), FNiagaraEditorUtilities::UserParameters::GetUserParameterBindingsForUserParameter(Model.ToSharedRef(), Material, Scope).Num(), 4);
		TestEqual(TEXT("Renderer attribute bindings are found independently of graph pins"), FNiagaraEditorUtilities::GetVariableAttributeBindingsForParameter(Model.ToSharedRef(), Scalar, Scope).Num(), 2);
		const FNiagaraVariable WrongType(FNiagaraTypeDefinition::GetFloatDef(), Texture.GetName());
		TestTrue(TEXT("Same-name bindings with a different type do not match"), FNiagaraEditorUtilities::UserParameters::GetUserParameterBindingsForUserParameter(Model.ToSharedRef(), WrongType, Scope).IsEmpty());
		Scope = FNiagaraEditorUtilities::FNiagaraActionScopeConfig(System->GetEmitterHandle(0).GetId());
		TestEqual(TEXT("Emitter-only scope excludes system and other emitter data interfaces"), FNiagaraEditorUtilities::UserParameters::GetUserParameterBindingsForUserParameter(Model.ToSharedRef(), Texture, Scope).Num(), 1);
		for (const TSharedRef<FNiagaraEmitterHandleViewModel>& EmitterModel : Model->GetEmitterHandleViewModels())
		{
			const TArray<FNiagaraVariable> Referenced = FNiagaraEditorUtilities::UserParameters::GetReferencedUserParametersFromEmitter(EmitterModel);
			TestTrue(TEXT("Emitter dependency discovery finds the nested material attribute binding"), Referenced.Contains(MaterialAttribute));
			TestTrue(TEXT("Emitter dependency discovery finds the texture data interface binding"), Referenced.Contains(Texture));
			TestTrue(TEXT("Emitter dependency discovery finds material user bindings"), Referenced.Contains(Material));
		}
		return !HasAnyErrors();
	}

	const FNiagaraVariable Target = Parameters == TEXT("RenameScalar") ? Scalar : Parameters == TEXT("RenameTexture") ? Texture : Parameters == TEXT("RenameMaterial") ? Material : MaterialAttribute;
	const FNiagaraVariable Renamed(Target.GetType(), FName(*(Target.GetName().ToString() + TEXT("Renamed"))));
	FNiagaraParameterPanelItem Item;
	Item.ScriptVariable = FNiagaraEditorUtilities::UserParameters::GetScriptVariableForUserParameter(Target, *System);
	if (!TestNotNull(TEXT("Rename target has editor metadata"), Item.ScriptVariable))
	{
		return false;
	}
	auto VerifyBindings = [this, &Target, &Renamed, &Scalar, &Texture, &Material, &MaterialAttribute, &UnrelatedTexture, &UnrelatedMaterial, &TextureInterfaces, OtherTexture, &Sprites, &Meshes, &System, &Model, &SystemReads, &EmitterReads](const FNiagaraVariable& Expected)
	{
		const FNiagaraVariable ExpectedScalar = Target == Scalar ? Expected : Scalar;
		const FNiagaraVariable ExpectedTexture = Target == Texture ? Expected : Texture;
		const FNiagaraVariable ExpectedMaterial = Target == Material ? Expected : Material;
		const FNiagaraVariable ExpectedMaterialAttribute = Target == MaterialAttribute ? Expected : MaterialAttribute;
		const FNiagaraVariable Absent = Expected == Target ? Renamed : Target;
		TestTrue(TEXT("Expected exposed parameter exists"), System->GetExposedParameters().IndexOf(Expected) != INDEX_NONE);
		for (UNiagaraDataInterfaceTexture* DataInterface : TextureInterfaces)
		{
			TestEqual(TEXT("System and emitter data interface bindings follow the operation"), DataInterface->TextureUserParameter.Parameter, ExpectedTexture);
		}
		for (UNiagaraSpriteRendererProperties* Sprite : Sprites)
		{
			TestEqual(TEXT("Sprite attribute binding follows the operation"), Sprite->NormalizedAgeBinding.GetParamMapBindableVariable(), FNiagaraVariableBase(ExpectedScalar));
			TestEqual(TEXT("Sprite material binding follows the operation"), Sprite->MaterialUserParamBinding.Parameter, ExpectedMaterial);
		}
		for (UNiagaraMeshRendererProperties* Mesh : Meshes)
		{
			TestEqual(TEXT("Nested mesh material binding follows the operation"), Mesh->OverrideMaterials[1].UserParamBinding.Parameter, ExpectedMaterial);
			TestEqual(TEXT("Nested material attribute binding follows the operation"), Mesh->MaterialParameters.AttributeBindings[0].GetParamMapBindableVariable(), FNiagaraVariableBase(ExpectedMaterialAttribute));
			TestEqual(TEXT("Unrelated nested material binding is preserved"), Mesh->OverrideMaterials[2].UserParamBinding.Parameter, UnrelatedMaterial);
		}
		TestEqual(TEXT("Unrelated data interface binding is preserved"), OtherTexture->TextureUserParameter.Parameter, UnrelatedTexture);
		FNiagaraEditorUtilities::FNiagaraActionScopeConfig Scope;
		TestEqual(TEXT("Reference discovery finds every current data interface binding"), FNiagaraEditorUtilities::UserParameters::GetUserParameterBindingsForUserParameter(Model.ToSharedRef(), ExpectedTexture, Scope).Num(), TextureInterfaces.Num());
		TestEqual(TEXT("Reference discovery finds every current material user binding"), FNiagaraEditorUtilities::UserParameters::GetUserParameterBindingsForUserParameter(Model.ToSharedRef(), ExpectedMaterial, Scope).Num(), Sprites.Num() + Meshes.Num());
		TestEqual(TEXT("Reference discovery finds every current renderer attribute binding"), FNiagaraEditorUtilities::GetVariableAttributeBindingsForParameter(Model.ToSharedRef(), ExpectedScalar, Scope).Num(), Sprites.Num());
		const TArray<FNiagaraGraphParameterReference> GraphReferences = UE::Niagara::AssetOperations::Parameters::GetGraphParameterReferences(*System, ExpectedScalar);
		TestEqual(TEXT("Native graph discovery preserves every stage read and default-value pin"), GraphReferences.Num(), 20);
		for (const FNiagaraGraphParameterReference& Reference : SystemReads)
		{
			TestTrue(TEXT("Discovery preserves each system pin identity"), GraphReferences.Contains(Reference));
		}
		for (const TArray<FNiagaraGraphParameterReference>& References : EmitterReads)
		{
			for (const FNiagaraGraphParameterReference& Reference : References)
			{
				TestTrue(TEXT("Discovery preserves each emitter pin identity"), GraphReferences.Contains(Reference));
			}
		}
		TestTrue(TEXT("Graph discovery has no stale references to the absent name"), UE::Niagara::AssetOperations::Parameters::GetGraphParameterReferences(*System, Absent).IsEmpty());
		TestTrue(TEXT("User binding discovery has no stale references to the absent name"), FNiagaraEditorUtilities::UserParameters::GetUserParameterBindingsForUserParameter(Model.ToSharedRef(), Absent, Scope).IsEmpty());
		TestTrue(TEXT("Attribute binding discovery has no stale references to the absent name"), FNiagaraEditorUtilities::GetVariableAttributeBindingsForParameter(Model.ToSharedRef(), Absent, Scope).IsEmpty());
		for (const TSharedRef<FNiagaraEmitterHandleViewModel>& EmitterModel : Model->GetEmitterHandleViewModels())
		{
			const TArray<FNiagaraVariable> Referenced = FNiagaraEditorUtilities::UserParameters::GetReferencedUserParametersFromEmitter(EmitterModel);
			TestTrue(TEXT("Emitter discovery finds the current nested material attribute"), Referenced.Contains(ExpectedMaterialAttribute));
			TestTrue(TEXT("Emitter discovery finds the current texture binding"), Referenced.Contains(ExpectedTexture));
			TestTrue(TEXT("Emitter discovery finds the current material binding"), Referenced.Contains(ExpectedMaterial));
			TestFalse(TEXT("Emitter discovery has no stale references to the absent name"), Referenced.Contains(Absent));
		}
	};
	AddInfo(TEXT("Before rename"));
	VerifyBindings(Target);
	Panel->RenameParameter(Item, Renamed.GetName());
	TestTrue(TEXT("Old exposed parameter is removed immediately after rename"), System->GetExposedParameters().IndexOf(Target) == INDEX_NONE);
	System->WaitForCompilationComplete(false, false);
	AddInfo(TEXT("After rename and compilation"));
	VerifyBindings(Renamed);
	TestTrue(TEXT("Old exposed parameter was removed"), System->GetExposedParameters().IndexOf(Target) == INDEX_NONE);
	TestTrue(TEXT("Undo mixed binding rename succeeds"), GEditor->UndoTransaction());
	AddInfo(TEXT("After Undo"));
	VerifyBindings(Target);
	TestTrue(TEXT("Redo mixed binding rename succeeds"), GEditor->RedoTransaction());
	AddInfo(TEXT("After Redo"));
	VerifyBindings(Renamed);
	return !HasAnyErrors();
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FNiagaraLightweightParameterBindingsTest, "System.Plugins.Niagara.Editor.ParameterReferences.LightweightBindings", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FNiagaraLightweightParameterBindingsTest::RunTest(const FString& Parameters)
{
	TStrongObjectPtr<UNiagaraEmitter> Source(FNiagaraEditorTestUtilities::CreateEmptyTestEmitter());
	TStrongObjectPtr<UNiagaraSystem> System(FNiagaraEditorTestUtilities::CreateTestSystemForEmitter(Source.Get()));
	FNiagaraSystemViewModelOptions Options;
	Options.bCanAutoCompile = false;
	Options.bCanSimulate = false;
	Options.bCompileForEdit = false;
	TSharedRef<FNiagaraSystemViewModel> Model = MakeShared<FNiagaraSystemViewModel>();
	Model->Initialize(*System, Options);
	ON_SCOPE_EXIT
	{
		System->KillAllActiveCompilations();
		Model->Cleanup();
	};
	UNiagaraStatelessEmitter* Emitter = NewObject<UNiagaraStatelessEmitter>(System.Get(), NAME_None, RF_Transactional);
	FNiagaraEmitterHandle& Handle = System->GetEmitterHandle(0);
	Handle.SetStatelessEmitter(Emitter);
	Handle.SetEmitterMode(*System, ENiagaraEmitterMode::Stateless);
	const FNiagaraVariable Rate(FNiagaraTypeDefinition::GetFloatDef(), FName("User.SpawnRate"));
	const FNiagaraVariable ExpressionParameter(Rate.GetType(), FName("User.ExpressionRate"));
	const FNiagaraVariable Inactive(FNiagaraTypeDefinition::GetIntDef(), FName("User.InactiveBinding"));
	const FNiagaraVariable Material(FNiagaraTypeDefinition(UMaterialInterface::StaticClass()), FName("User.LightweightMaterial"));
	for (const FNiagaraVariable& Parameter : { Rate, ExpressionParameter, Inactive, Material })
	{
		System->GetExposedParameters().AddParameter(Parameter);
	}
	FNiagaraStatelessSpawnInfo& Spawn = Emitter->AddSpawnInfo();
	Spawn.Type = ENiagaraStatelessSpawnInfoType::Rate;
	Spawn.Rate.Mode = ENiagaraDistributionMode::Binding;
	Spawn.Rate.ParameterBinding = Rate;
	Spawn.bSpawnProbabilityEnabled = true;
	Spawn.SpawnProbability.Mode = ENiagaraDistributionMode::Expression;
	Spawn.SpawnProbability.ParameterExpression = FInstancedStruct(StaticStruct<FNiagaraStatelessExpressionFloatAdd>());
	FNiagaraStatelessExpressionFloatAdd& Add = Spawn.SpawnProbability.ParameterExpression.GetMutable<FNiagaraStatelessExpressionFloatAdd>();
	Add.A = FInstancedStruct(StaticStruct<FNiagaraStatelessExpressionFloatBinding>());
	Add.A.GetMutable<FNiagaraStatelessExpressionFloatBinding>().A = ExpressionParameter.GetName();
	Spawn.bLoopCountLimitEnabled = true;
	Spawn.LoopCountLimit.ParameterBinding = Inactive;
	UNiagaraSpriteRendererProperties* Renderer = NewObject<UNiagaraSpriteRendererProperties>(Emitter, NAME_None, RF_Transactional);
	Renderer->MaterialUserParamBinding.Parameter = Material;
	Emitter->AddRenderer(Renderer, FGuid());
	const TSharedRef<FNiagaraEmitterHandleViewModel> EmitterModel = Model->GetEmitterHandleViewModels()[0];
	TArray<FNiagaraVariable> Referenced = FNiagaraEditorUtilities::UserParameters::GetReferencedUserParametersFromEmitter(EmitterModel);
	TestTrue(TEXT("Lightweight discovery finds a spawn binding nested in its spawn-info array"), Referenced.Contains(Rate));
	TestTrue(TEXT("Lightweight discovery finds an expression binding inside nested instanced structs"), Referenced.Contains(ExpressionParameter));
	TestTrue(TEXT("Lightweight discovery includes renderer material bindings"), Referenced.Contains(Material));
	TestFalse(TEXT("A stored binding in constant distribution mode is not a reference"), Referenced.Contains(Inactive));
	const FNiagaraVariable Renamed(Rate.GetType(), FName("User.RenamedSpawnRate"));
	FNiagaraEditorUtilities::FNiagaraActionScopeConfig Scope(Handle.GetId());
	FNiagaraEditorUtilities::UserParameters::ReplaceUserParameterReferences(Model, Rate, Renamed, Scope);
	Referenced = FNiagaraEditorUtilities::UserParameters::GetReferencedUserParametersFromEmitter(EmitterModel);
	TestTrue(TEXT("Discovery finds the renamed spawn binding"), Referenced.Contains(Renamed));
	TestFalse(TEXT("Discovery does not retain the old spawn binding name"), Referenced.Contains(Rate));
	Spawn.SpawnProbability.Mode = ENiagaraDistributionMode::UniformConstant;
	Referenced = FNiagaraEditorUtilities::UserParameters::GetReferencedUserParametersFromEmitter(EmitterModel);
	TestFalse(TEXT("Switching out of expression mode removes its reference"), Referenced.Contains(ExpressionParameter));
	return !HasAnyErrors();
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FNiagaraScriptScopePythonTest, "System.Plugins.Niagara.Editor.ParameterReferences.PythonScope", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FNiagaraScriptScopePythonTest::RunTest(const FString& Parameters)
{
	IPythonScriptPlugin* Python = IPythonScriptPlugin::Get();
	if (Python == nullptr || !Python->IsPythonAvailable())
	{
		AddWarning(TEXT("Python is unavailable; the script scope binding test was skipped."));
		return true;
	}

	FPythonCommandEx Command;
	Command.ExecutionMode = EPythonCommandExecutionMode::ExecuteFile;
	Command.FileExecutionScope = EPythonFileExecutionScope::Private;
	Command.Flags = EPythonCommandFlags::Unattended;
	Command.Command = TEXT(
		"import unreal\n"
		"scope = unreal.NiagaraScriptScope()\n"
		"assert scope.include_system_scripts and scope.include_emitter_scripts\n"
		"assert len(scope.emitter_handle_ids) == 0\n"
		"emitter_id = unreal.GuidLibrary.new_guid()\n"
		"scope.include_system_scripts = False\n"
		"scope.emitter_handle_ids = [emitter_id]\n"
		"assert not scope.include_system_scripts and scope.include_emitter_scripts\n"
		"assert [value.to_string() for value in scope.emitter_handle_ids] == [emitter_id.to_string()]\n"
		"scope.emitter_handle_ids = []\n"
		"scope.include_emitter_scripts = False\n"
		"assert len(scope.emitter_handle_ids) == 0 and not scope.include_emitter_scripts\n"
		"configured = unreal.NiagaraScriptScope(include_system_scripts=False, emitter_handle_ids=[emitter_id])\n"
		"assert not configured.include_system_scripts and configured.include_emitter_scripts\n"
		"assert [value.to_string() for value in configured.emitter_handle_ids] == [emitter_id.to_string()]\n"
		"assert unreal.NiagaraScriptScope().include_system_scripts\n");
	if (!Python->ExecPythonCommandEx(Command))
	{
		AddError(FString::Printf(TEXT("Script scope Python binding failed: %s"), *Command.CommandResult));
		return false;
	}

	return !HasAnyErrors();
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FNiagaraActiveScriptParameterReferencesTest, "System.Plugins.Niagara.Editor.ParameterReferences.ActiveScratchpad", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FNiagaraActiveScriptParameterReferencesTest::RunTest(const FString& Parameters)
{
	using namespace NiagaraParameterReferenceTests;
	TStrongObjectPtr<UNiagaraEmitter> Emitter(FNiagaraEditorTestUtilities::CreateEmptyTestEmitter());
	TStrongObjectPtr<UNiagaraSystem> System(FNiagaraEditorTestUtilities::CreateTestSystemForEmitter(Emitter.Get()));
	UAssetEditorSubsystem* Editors = GEditor->GetEditorSubsystem<UAssetEditorSubsystem>();
	ON_SCOPE_EXIT
	{
		System->KillAllActiveCompilations();
		Editors->CloseAllEditorsForAsset(System.Get());
	};
	if (!TestTrue(TEXT("System asset editor opens"), Editors->OpenEditorForAsset(System.Get(), EToolkitMode::Standalone, nullptr, false)))
	{
		return false;
	}

	IAssetEditorInstance* Editor = Editors->FindEditorForAsset(System.Get(), false);
	if (!TestNotNull(TEXT("System toolkit is registered"), Editor))
	{
		return false;
	}

	FNiagaraSystemToolkit* Toolkit = static_cast<FNiagaraSystemToolkit*>(Editor);
	TSharedPtr<FNiagaraSystemViewModel> Model = Toolkit->GetSystemViewModel();
	if (!TestTrue(TEXT("Toolkit has a system view model"), Model.IsValid()))
	{
		return false;
	}

	TSharedPtr<FNiagaraScratchPadScriptViewModel> Scratch = Model->GetScriptScratchPadViewModel()->CreateNewScript(ENiagaraScriptUsage::Module, ENiagaraScriptUsage::ParticleUpdateScript, FNiagaraTypeDefinition());
	if (!TestTrue(TEXT("Scratchpad creation succeeds"), Scratch.IsValid()))
	{
		return false;
	}

	const FVersionedNiagaraScript& Script = Scratch->GetEditScript();
	UNiagaraScriptSource* Source = Cast<UNiagaraScriptSource>(Script.Script->GetSource(Script.Version));
	if (!TestNotNull(TEXT("Scratchpad has an editable source"), Source))
	{
		return false;
	}

	const FNiagaraVariable Parameter(FNiagaraTypeDefinition::GetFloatDef(), FName("User.ScratchOnly"));
	UNiagaraNodeAssignment* Assignment = nullptr;
	UEdGraphPin* ReadPin = AddLinkedRead(*this, *Source->NodeGraph, ENiagaraScriptUsage::Module, FNiagaraVariable(Parameter.GetType(), FName("Local.ReferenceResult")), Parameter, Assignment);
	if (!TestNotNull(TEXT("Scratchpad has a connected read"), ReadPin))
	{
		return false;
	}

	Model->GetScriptScratchPadViewModel()->FocusScratchPadScriptViewModel(Scratch.ToSharedRef());
	TestTrue(TEXT("Document selects the editable scratchpad"), Model->GetDocumentViewModel()->GetActiveDocumentScriptViewModel() == Scratch);
	const FNiagaraGraphParameterReference Expected(ReadPin->PersistentGuid, ReadPin->GetOwningNode());
	TestTrue(TEXT("All scope includes active scratchpad edits"), Model->GetGraphParameterReferences(Parameter, ENiagaraGetGraphParameterReferencesMode::AllGraphs).Contains(Expected));
	TestTrue(TEXT("Selected scope includes active scratchpad edits"), Model->GetGraphParameterReferences(Parameter, ENiagaraGetGraphParameterReferencesMode::SelectedGraphs).Contains(Expected));
	return !HasAnyErrors();
}

#endif
