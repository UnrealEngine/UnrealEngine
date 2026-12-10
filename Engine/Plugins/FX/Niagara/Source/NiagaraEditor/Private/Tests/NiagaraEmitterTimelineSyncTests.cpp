// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Misc/AutomationTest.h"

#if WITH_DEV_AUTOMATION_TESTS

#include "EdGraphSchema_Niagara.h"
#include "Editor.h"
#include "Editor/TransBuffer.h"
#include "ISequencer.h"
#include "MovieScene.h"
#include "MovieSceneSequence.h"
#include "NiagaraEditorUtilities.h"
#include "NiagaraEmitter.h"
#include "NiagaraEmitterFactoryNew.h"
#include "NiagaraGraph.h"
#include "NiagaraNodeFunctionCall.h"
#include "NiagaraNodeOutput.h"
#include "NiagaraScript.h"
#include "NiagaraScriptSource.h"
#include "NiagaraStackFunctionInputBinder.h"
#include "NiagaraSystem.h"
#include "NiagaraSystemFactoryNew.h"
#include "Sequencer/NiagaraSequence/MovieSceneNiagaraEmitterTrack.h"
#include "Sequencer/NiagaraSequence/Sections/MovieSceneNiagaraEmitterSection.h"
#include "UObject/StrongObjectPtr.h"
#include "UObject/Package.h"
#include "UObject/UObjectGlobals.h"
#include "ViewModels/NiagaraEmitterHandleViewModel.h"
#include "ViewModels/NiagaraSystemViewModel.h"
#include "ViewModels/Stack/NiagaraStackGraphUtilities.h"

namespace NiagaraEmitterTimelineSyncTestsPrivate
{
	const TCHAR* EmitterStatePath = TEXT("/Niagara/Modules/Emitter/EmitterState.EmitterState");
	const TCHAR* SpawnBurstPath = TEXT("/Niagara/Modules/Emitter/SpawnBurst_Instantaneous.SpawnBurst_Instantaneous");
	const FName TimelineInputUsageKey("TimelineInputUsage");

	/** Module input values the fixture writes before the system view model builds the timeline. All are exact at any tick resolution the editor uses. */
	struct FTimelineValues
	{
		float LoopDelay = 0.5f;
		float LoopDuration = 2.0f;
		float BurstTime = 0.25f;
		bool bUseLoopDelay = true;
	};

	UNiagaraNodeOutput* GetEmitterUpdateOutput(const FVersionedNiagaraEmitter& Emitter)
	{
		FVersionedNiagaraEmitterData* EmitterData = Emitter.GetEmitterData();
		UNiagaraScriptSource* Source = EmitterData != nullptr ? Cast<UNiagaraScriptSource>(EmitterData->GraphSource) : nullptr;
		return Source != nullptr ? Source->NodeGraph->FindOutputNode(ENiagaraScriptUsage::EmitterUpdateScript) : nullptr;
	}

	UNiagaraNodeFunctionCall* FindModule(const FVersionedNiagaraEmitter& Emitter, const TCHAR* ScriptPath)
	{
		UNiagaraNodeOutput* OutputNode = GetEmitterUpdateOutput(Emitter);
		if (OutputNode == nullptr)
		{
			return nullptr;
		}
		TArray<FNiagaraStackGraphUtilities::FStackNodeGroup> StackGroups;
		FNiagaraStackGraphUtilities::GetStackNodeGroups(*OutputNode, StackGroups);
		for (const FNiagaraStackGraphUtilities::FStackNodeGroup& StackGroup : StackGroups)
		{
			UNiagaraNodeFunctionCall* Module = Cast<UNiagaraNodeFunctionCall>(StackGroup.EndNode);
			if (Module != nullptr && Module->FunctionScript != nullptr && Module->FunctionScript->GetPathName() == ScriptPath)
			{
				return Module;
			}
		}
		return nullptr;
	}
}

/**
 * The system editor timeline shows each emitter as a track. Its section spans the time range of the emitter update module tagged
 * TimelineMode=TimeRange (EmitterState: Loop Delay and Loop Duration), and its keys are the modules tagged TimelineMode=Key (the
 * spawn burst time, relative to the section start). Editing the section or a key writes the module inputs back, and toggling the
 * section toggles the emitter. A wrong mapping silently changes loop timing or burst times of the emitter being edited.
 */
BEGIN_DEFINE_SPEC(FNiagaraEmitterTimelineSyncSpec, "Niagara.Editor.Timeline.EmitterSectionSync", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
	TStrongObjectPtr<UNiagaraSystem> System;
	TSharedPtr<FNiagaraSystemViewModel> SystemViewModel;
	TStrongObjectPtr<UTransactor> OriginalTransactor;
	TStrongObjectPtr<UTransBuffer> Transactions;
	ITransaction* OriginalTransaction = nullptr;
	FVersionedNiagaraEmitter Instance;
	UNiagaraNodeFunctionCall* EmitterState = nullptr;
	UNiagaraNodeFunctionCall* SpawnBurst = nullptr;
	FFrameRate TickResolution;

	/** Finds the module input that carries a timeline usage, by the module's own metadata, and returns its full input name. */
	FName FindTimelineInput(UNiagaraNodeFunctionCall& Module, const FString& Usage)
	{
		TArray<FNiagaraVariable> Inputs;
		FNiagaraStackGraphUtilities::GetStackFunctionInputs(Module, Inputs, FNiagaraStackGraphUtilities::ENiagaraGetStackFunctionInputPinsOptions::ModuleInputsOnly);
		for (const FNiagaraVariable& Input : Inputs)
		{
			TOptional<FNiagaraVariableMetaData> MetaData = Module.GetCalledGraph() != nullptr ? Module.GetCalledGraph()->GetMetaData(Input) : TOptional<FNiagaraVariableMetaData>();
			const FString* Value = MetaData.IsSet() ? MetaData->PropertyMetaData.Find(NiagaraEmitterTimelineSyncTestsPrivate::TimelineInputUsageKey) : nullptr;
			if (Value != nullptr && *Value == Usage)
			{
				return Input.GetName();
			}
		}
		AddError(FString::Printf(TEXT("Timeline fixture precondition failed: %s has no input with timeline usage '%s'"), *Module.GetFunctionName(), *Usage));
		return NAME_None;
	}

	/** The rapid iteration parameter in which the stack keeps a float module input's local value. */
	FNiagaraVariable GetLocalValueParameter(UNiagaraNodeFunctionCall& Module, const FString& Usage)
	{
		const FName InputName = FindTimelineInput(Module, Usage);
		const FNiagaraParameterHandle AliasedHandle = FNiagaraParameterHandle::CreateAliasedModuleParameterHandle(FNiagaraParameterHandle(InputName), &Module);
		return FNiagaraStackGraphUtilities::CreateRapidIterationParameter(System->GetEmitterHandle(0).GetUniqueInstanceName(), ENiagaraScriptUsage::EmitterUpdateScript,
			AliasedHandle.GetParameterHandleString(), FNiagaraTypeDefinition::GetFloatDef());
	}

	UNiagaraScript* GetEmitterUpdateScript() const
	{
		return Instance.GetEmitterData()->GetScript(ENiagaraScriptUsage::EmitterUpdateScript, FGuid());
	}

	void SetLocalValue(UNiagaraNodeFunctionCall& Module, const FString& Usage, float Value)
	{
		GetEmitterUpdateScript()->RapidIterationParameters.SetParameterValue(Value, GetLocalValueParameter(Module, Usage), true);
	}

	TOptional<float> GetLocalValue(UNiagaraNodeFunctionCall& Module, const FString& Usage)
	{
		const FNiagaraVariable Parameter = GetLocalValueParameter(Module, Usage);
		const FNiagaraParameterStore& Parameters = GetEmitterUpdateScript()->RapidIterationParameters;
		if (Parameters.IndexOf(Parameter) == INDEX_NONE)
		{
			return TOptional<float>();
		}
		return Parameters.GetParameterValue<float>(Parameter);
	}

	/**
	 * Builds a system with one emitter made like a new editor emitter (with EmitterState) plus an instantaneous spawn burst in emitter
	 * update, writes the given input values, then opens a system view model, which builds the timeline from the modules.
	 */
	bool Build(const NiagaraEmitterTimelineSyncTestsPrivate::FTimelineValues& Values)
	{
		using namespace NiagaraEmitterTimelineSyncTestsPrivate;
		if (!Transactions.IsValid())
		{
			return false;
		}
		UNiagaraEmitter* Emitter = NewObject<UNiagaraEmitter>(GetTransientPackage(), NAME_None, RF_Transient | RF_Transactional);
		UNiagaraEmitterFactoryNew::InitializeEmitter(Emitter, true);
		UNiagaraScript* SpawnBurstScript = LoadObject<UNiagaraScript>(nullptr, SpawnBurstPath);
		UNiagaraNodeOutput* SourceOutput = GetEmitterUpdateOutput(FVersionedNiagaraEmitter(Emitter, Emitter->GetExposedVersion().VersionGuid));
		if (!TestNotNull(TEXT("The spawn burst module script loads"), SpawnBurstScript) || !TestNotNull(TEXT("The new emitter has an emitter update stack"), SourceOutput))
		{
			return false;
		}
		if (!TestNotNull(TEXT("The spawn burst module is added to emitter update"), FNiagaraStackGraphUtilities::AddScriptModuleToStack(SpawnBurstScript, *SourceOutput)))
		{
			return false;
		}

		System.Reset(NewObject<UNiagaraSystem>(GetTransientPackage(), NAME_None, RF_Transient | RF_Transactional));
		UNiagaraSystemFactoryNew::InitializeSystem(System.Get(), true);
		FNiagaraEditorUtilities::AddEmitterToSystem(*System, *Emitter, Emitter->GetExposedVersion().VersionGuid);
		if (!TestEqual(TEXT("The system has one emitter"), System->GetEmitterHandles().Num(), 1))
		{
			return false;
		}
		Instance = System->GetEmitterHandle(0).GetInstance();
		EmitterState = FindModule(Instance, EmitterStatePath);
		SpawnBurst = FindModule(Instance, SpawnBurstPath);
		if (!TestNotNull(TEXT("The emitter has EmitterState in emitter update"), EmitterState) || !TestNotNull(TEXT("The emitter has the spawn burst in emitter update"), SpawnBurst))
		{
			return false;
		}

		SetLocalValue(*EmitterState, TEXT("StartTime"), Values.LoopDelay);
		SetLocalValue(*EmitterState, TEXT("Length"), Values.LoopDuration);
		SetLocalValue(*SpawnBurst, TEXT("KeyTime"), Values.BurstTime);

		// The loop delay toggle is not a rapid iteration type, so it is written the way the timeline itself writes it.
		FNiagaraStackFunctionInputBinder UseStartTimeBinder;
		FText BindError;
		const FCompileConstantResolver ConstantResolver(Instance, ENiagaraScriptUsage::EmitterUpdateScript);
		const bool bBound = UseStartTimeBinder.TryBind(GetEmitterUpdateScript(), { System->GetSystemUpdateScript() }, ConstantResolver, System->GetEmitterHandle(0).GetUniqueInstanceName(),
			EmitterState, TimelineInputUsageKey, TEXT("UseStartTime"), FNiagaraTypeDefinition::GetBoolDef(), true, BindError);
		if (!TestTrue(FString::Printf(TEXT("The loop delay toggle of EmitterState binds: %s"), *BindError.ToString()), bBound && UseStartTimeBinder.IsValid()))
		{
			return false;
		}
		UseStartTimeBinder.SetValue<bool>(Values.bUseLoopDelay);
		if (Values.LoopDuration < 0.0f)
		{
			AddExpectedError(TEXT("Invalid length in niagara editor timeline"), EAutomationExpectedErrorFlags::Contains, 0);
		}

		FNiagaraSystemViewModelOptions Options;
		Options.bCanAutoCompile = false;
		Options.bCanSimulate = false;
		SystemViewModel = MakeShared<FNiagaraSystemViewModel>();
		SystemViewModel->Initialize(*System, Options);
		if (!TestTrue(TEXT("The system view model has a sequencer"), SystemViewModel->GetSequencer().IsValid()))
		{
			return false;
		}
		TickResolution = GetMovieScene()->GetTickResolution();
		UMovieSceneNiagaraEmitterTrack* Track = GetTrack();
		if (!TestNotNull(TEXT("The timeline has a track for the emitter handle"), Track))
		{
			return false;
		}
		for (const FText& Error : Track->GetSectionInitializationErrors())
		{
			AddError(FString::Printf(TEXT("The emitter track has a section initialization error: %s"), *Error.ToString()));
		}
		return TestEqual(TEXT("The emitter track has one section"), Track->GetAllSections().Num(), 1) && TestNotNull(TEXT("The section is an emitter section"), GetSection());
	}

	UMovieScene* GetMovieScene()
	{
		return SystemViewModel->GetSequencer()->GetFocusedMovieSceneSequence()->GetMovieScene();
	}

	UMovieSceneNiagaraEmitterTrack* GetTrack()
	{
		const FGuid HandleId = System->GetEmitterHandle(0).GetId();
		for (UMovieSceneTrack* Track : GetMovieScene()->GetTracks())
		{
			UMovieSceneNiagaraEmitterTrack* EmitterTrack = Cast<UMovieSceneNiagaraEmitterTrack>(Track);
			if (EmitterTrack != nullptr && EmitterTrack->GetEmitterHandleId() == HandleId)
			{
				return EmitterTrack;
			}
		}
		return nullptr;
	}

	UMovieSceneNiagaraEmitterSection* GetSection()
	{
		UMovieSceneNiagaraEmitterTrack* Track = GetTrack();
		return Track != nullptr && Track->GetAllSections().Num() > 0 ? Cast<UMovieSceneNiagaraEmitterSection>(Track->GetAllSections()[0]) : nullptr;
	}

	FMovieSceneNiagaraEmitterChannel* GetKeyChannel(UMovieSceneNiagaraEmitterSection& Section)
	{
		TArrayView<FMovieSceneNiagaraEmitterChannel*> Channels = Section.GetChannelProxy().GetChannels<FMovieSceneNiagaraEmitterChannel>();
		return Channels.Num() == 1 ? Channels[0] : nullptr;
	}

	FFrameNumber ToFrame(double Seconds) const
	{
		return (Seconds * TickResolution).RoundToFrame();
	}

	/** Selects an enum static switch entry on a module node by its authored name, independent of the editor culture. */
	bool SetStaticSwitch(UNiagaraNodeFunctionCall& Module, FName SwitchName, const FString& EntryName)
	{
		for (UEdGraphPin* Pin : Module.Pins)
		{
			if (Pin == nullptr || Pin->Direction != EGPD_Input || Pin->PinName != SwitchName)
			{
				continue;
			}
			const UEnum* Enum = Cast<UEnum>(Pin->PinType.PinSubCategoryObject.Get());
			if (Enum == nullptr)
			{
				break;
			}
			for (int32 EnumIndex = 0; EnumIndex < Enum->NumEnums() - 1; ++EnumIndex)
			{
				const FString DisplayName = Enum->GetAuthoredNameStringByIndex(EnumIndex);
				if (DisplayName != EntryName && !DisplayName.StartsWith(EntryName + TEXT(" ")))
				{
					continue;
				}
				FNiagaraVariable Variable = UEdGraphSchema_Niagara::PinToNiagaraVariable(Pin, false);
				const int32 Value = int32(Enum->GetValueByIndex(EnumIndex));
				if (Variable.GetSizeInBytes() != int32(sizeof(Value)))
				{
					break;
				}
				Variable.SetData(reinterpret_cast<const uint8*>(&Value));
				const UEdGraphSchema_Niagara* Schema = GetDefault<UEdGraphSchema_Niagara>();
				FString DefaultValue;
				if (!Schema->TryGetPinDefaultValueFromNiagaraVariable(Variable, DefaultValue))
				{
					break;
				}
				Schema->TrySetDefaultValue(*Pin, DefaultValue, true);
				// A switch change alters which module inputs exist, so the graph must be marked changed for input lookups to see it.
				Module.MarkNodeRequiresSynchronization(TEXT("Static switch value changed"), true);
				return true;
			}
			break;
		}
		AddError(FString::Printf(TEXT("Timeline fixture precondition failed: %s has no static switch %s with an entry %s"), *Module.GetFunctionName(), *SwitchName.ToString(), *EntryName));
		return false;
	}

	/** Binds an EmitterState input by its timeline usage, as the timeline does; fails the test if the input is missing or hidden. */
	bool BindEmitterStateInput(const TCHAR* Usage, const FNiagaraTypeDefinition& Type, FNiagaraStackFunctionInputBinder& OutBinder)
	{
		FText BindError;
		const FCompileConstantResolver ConstantResolver(Instance, ENiagaraScriptUsage::EmitterUpdateScript);
		const bool bBound = OutBinder.TryBind(GetEmitterUpdateScript(), { System->GetSystemUpdateScript() }, ConstantResolver, System->GetEmitterHandle(0).GetUniqueInstanceName(),
			EmitterState, NiagaraEmitterTimelineSyncTestsPrivate::TimelineInputUsageKey, Usage, Type, true, BindError);
		return TestTrue(FString::Printf(TEXT("The EmitterState input with timeline usage %s binds: %s"), Usage, *BindError.ToString()), bBound && OutBinder.IsValid());
	}

	/**
	 * Builds the default fixture, switches EmitterState to its own life cycle with Loop Behavior Multiple so that Loop Count and the
	 * first-loop-only loop delay toggle exist, writes both, and opens a new system view model so the timeline is built from these values.
	 */
	bool BuildWithMultipleLoops(int32 LoopCount, bool bLoopDelayFirstLoopOnly)
	{
		if (Build(NiagaraEmitterTimelineSyncTestsPrivate::FTimelineValues()) == false || !SetStaticSwitch(*EmitterState, FName(TEXT("Life Cycle Mode")), TEXT("Self"))
			|| !SetStaticSwitch(*EmitterState, FName(TEXT("Loop Behavior")), TEXT("Multiple")))
		{
			return false;
		}
		FNiagaraStackFunctionInputBinder NumLoopsBinder;
		FNiagaraStackFunctionInputBinder FirstLoopOnlyBinder;
		if (!BindEmitterStateInput(TEXT("NumLoops"), FNiagaraTypeDefinition::GetIntDef(), NumLoopsBinder)
			|| !BindEmitterStateInput(TEXT("StartTimeIncludedInFirstLoopOnly"), FNiagaraTypeDefinition::GetBoolDef(), FirstLoopOnlyBinder))
		{
			return false;
		}
		NumLoopsBinder.SetValue<int32>(LoopCount);
		FirstLoopOnlyBinder.SetValue<bool>(bLoopDelayFirstLoopOnly);

		SystemViewModel->Cleanup();
		FNiagaraSystemViewModelOptions Options;
		Options.bCanAutoCompile = false;
		Options.bCanSimulate = false;
		SystemViewModel = MakeShared<FNiagaraSystemViewModel>();
		SystemViewModel->Initialize(*System, Options);
		if (!TestTrue(TEXT("The rebuilt system view model has a sequencer"), SystemViewModel->GetSequencer().IsValid()))
		{
			return false;
		}
		TickResolution = GetMovieScene()->GetTickResolution();
		UMovieSceneNiagaraEmitterTrack* Track = GetTrack();
		if (!TestNotNull(TEXT("The rebuilt timeline has a track for the emitter handle"), Track))
		{
			return false;
		}
		for (const FText& Error : Track->GetSectionInitializationErrors())
		{
			AddError(FString::Printf(TEXT("The rebuilt emitter track has a section initialization error: %s"), *Error.ToString()));
		}
		return TestNotNull(TEXT("The rebuilt timeline has an emitter section"), GetSection());
	}

	/** The section's first-loop-only flag, read through its edit property as the details panel reads it. */
	FBoolProperty* GetFirstLoopOnlyProperty()
	{
		FBoolProperty* Property = FindFProperty<FBoolProperty>(UMovieSceneNiagaraEmitterSection::StaticClass(), TEXT("bStartTimeIncludedInFirstLoopOnly"));
		TestNotNull(TEXT("The emitter section has an editable first-loop-only property"), Property);
		return Property;
	}

	FIntProperty* GetNumLoopsProperty()
	{
		FIntProperty* Property = FindFProperty<FIntProperty>(UMovieSceneNiagaraEmitterSection::StaticClass(), TEXT("NumLoops"));
		TestNotNull(TEXT("The emitter section has an editable loop count property"), Property);
		return Property;
	}

	/** Reports a section edit the way the sequencer UI does after a drag. */
	void NotifySectionEdited()
	{
		SystemViewModel->GetSequencer()->NotifyMovieSceneDataChanged(EMovieSceneDataChangeType::TrackValueChanged);
	}
END_DEFINE_SPEC(FNiagaraEmitterTimelineSyncSpec)

void FNiagaraEmitterTimelineSyncSpec::Define()
{
	using namespace NiagaraEmitterTimelineSyncTestsPrivate;

	BeforeEach([this]()
	{
		if (GUndo != nullptr || GIsTransacting || GEditor->IsTransactionActive())
		{
			AddError(TEXT("The timeline fixture cannot replace an active editor transaction buffer."));
			return;
		}
		// Graph and parameter edits open transactions; a private buffer keeps them out of the editor's undo history.
		OriginalTransactor.Reset(GEditor->Trans.Get());
		OriginalTransaction = GUndo;
		GUndo = nullptr;
		Transactions.Reset(NewObject<UTransBuffer>(GetTransientPackage()));
		Transactions->Initialize(1024 * 1024);
		GEditor->Trans = Transactions.Get();
	});

	AfterEach([this]()
	{
		if (SystemViewModel.IsValid())
		{
			SystemViewModel->Cleanup();
			SystemViewModel.Reset();
		}
		System.Reset();
		Instance = FVersionedNiagaraEmitter();
		EmitterState = nullptr;
		SpawnBurst = nullptr;
		if (Transactions.IsValid())
		{
			GEditor->Trans = OriginalTransactor.Get();
			GUndo = OriginalTransaction;
		}
		OriginalTransaction = nullptr;
		Transactions.Reset();
		OriginalTransactor.Reset();
	});

	It("Section range is the loop delay to the end of the loop duration", [this]()
	{
		if (Build(FTimelineValues()) == false)
		{
			return;
		}
		UMovieSceneNiagaraEmitterSection* Section = GetSection();
		TestEqual(TEXT("The section starts at the loop delay"), Section->GetInclusiveStartFrame(), ToFrame(0.5));
		TestEqual(TEXT("The section ends at loop delay plus loop duration"), Section->GetExclusiveEndFrame(), ToFrame(2.5));
	});

	It("Moving the section writes the loop delay and keeps the loop duration", [this]()
	{
		if (Build(FTimelineValues()) == false)
		{
			return;
		}
		UMovieSceneNiagaraEmitterSection* Section = GetSection();
		Section->SetRange(TRange<FFrameNumber>(ToFrame(1.5), ToFrame(3.5)));
		NotifySectionEdited();
		TestEqual(TEXT("A moved section writes its start as the loop delay"), GetLocalValue(*EmitterState, TEXT("StartTime")).Get(-1.0f), 1.5f);
		TestEqual(TEXT("A moved section keeps the loop duration (length, not end time)"), GetLocalValue(*EmitterState, TEXT("Length")).Get(-1.0f), 2.0f);
	});

	It("Resizing the section writes the loop duration", [this]()
	{
		if (Build(FTimelineValues()) == false)
		{
			return;
		}
		UMovieSceneNiagaraEmitterSection* Section = GetSection();
		Section->SetRange(TRange<FFrameNumber>(ToFrame(0.5), ToFrame(3.5)));
		NotifySectionEdited();
		TestEqual(TEXT("A resized section keeps the loop delay"), GetLocalValue(*EmitterState, TEXT("StartTime")).Get(-1.0f), 0.5f);
		TestEqual(TEXT("A resized section writes its length as the loop duration"), GetLocalValue(*EmitterState, TEXT("Length")).Get(-1.0f), 3.0f);
	});

	It("Without loop delay the section starts at zero and a move does not write the loop delay", [this]()
	{
		FTimelineValues Values;
		Values.bUseLoopDelay = false;
		if (Build(Values) == false)
		{
			return;
		}
		UMovieSceneNiagaraEmitterSection* Section = GetSection();
		TestEqual(TEXT("With the loop delay off the section starts at zero"), Section->GetInclusiveStartFrame(), FFrameNumber(0));
		TestEqual(TEXT("With the loop delay off the section ends at the loop duration"), Section->GetExclusiveEndFrame(), ToFrame(2.0));

		Section->SetRange(TRange<FFrameNumber>(ToFrame(1.0), ToFrame(3.0)));
		NotifySectionEdited();
		TestEqual(TEXT("With the loop delay off a moved section does not write the loop delay"), GetLocalValue(*EmitterState, TEXT("StartTime")).Get(-1.0f), 0.5f);
		TestEqual(TEXT("With the loop delay off a moved section keeps the loop duration"), GetLocalValue(*EmitterState, TEXT("Length")).Get(-1.0f), 2.0f);
		TestEqual(TEXT("With the loop delay off a moved section returns to zero"), Section->GetInclusiveStartFrame(), FFrameNumber(0));
	});

	It("Burst key is placed relative to the section start and a key move writes the burst time", [this]()
	{
		if (Build(FTimelineValues()) == false)
		{
			return;
		}
		UMovieSceneNiagaraEmitterSection* Section = GetSection();
		FMovieSceneNiagaraEmitterChannel* Channel = GetKeyChannel(*Section);
		if (!TestNotNull(TEXT("The section has one key channel for the spawn burst"), Channel) || !TestEqual(TEXT("The key channel has one key"), Channel->GetNumKeys(), 1))
		{
			return;
		}
		TestEqual(TEXT("The burst key is at section start plus the burst time"), Channel->GetTimes()[0], ToFrame(0.75));
		TestEqual(TEXT("The burst key belongs to the spawn burst module"), Channel->GetValues()[0].ModuleId, SpawnBurst->NodeGuid);

		Channel->GetData().MoveKey(0, ToFrame(1.5));
		NotifySectionEdited();
		TestEqual(TEXT("A moved burst key writes its time relative to the section start"), GetLocalValue(*SpawnBurst, TEXT("KeyTime")).Get(-1.0f), 1.0f);
		TestEqual(TEXT("A moved burst key leaves the loop delay"), GetLocalValue(*EmitterState, TEXT("StartTime")).Get(-1.0f), 0.5f);
	});

	It("Toggling the section active state toggles the emitter", [this]()
	{
		if (Build(FTimelineValues()) == false)
		{
			return;
		}
		TSharedPtr<FNiagaraEmitterHandleViewModel> HandleViewModel = SystemViewModel->GetEmitterHandleViewModelById(System->GetEmitterHandle(0).GetId());
		if (!TestNotNull(TEXT("The system view model has the emitter handle"), HandleViewModel.Get()) || !TestTrue(TEXT("The emitter starts enabled"), HandleViewModel->GetIsEnabled()))
		{
			return;
		}
		UMovieSceneNiagaraEmitterSection* Section = GetSection();
		Section->SetIsActive(false);
		NotifySectionEdited();
		TestFalse(TEXT("Deactivating the section disables the emitter"), HandleViewModel->GetIsEnabled());
		TestFalse(TEXT("Deactivating the section disables the emitter handle"), System->GetEmitterHandle(0).GetIsEnabled());

		Section->SetIsActive(true);
		NotifySectionEdited();
		TestTrue(TEXT("Activating the section enables the emitter"), HandleViewModel->GetIsEnabled());
	});

	It("Negative loop duration is clamped to an empty section with an error", [this]()
	{
		FTimelineValues Values;
		Values.LoopDuration = -1.0f;
		if (Build(Values) == false)
		{
			return;
		}
		UMovieSceneNiagaraEmitterSection* Section = GetSection();
		TestEqual(TEXT("A negative length section starts at the loop delay"), Section->GetInclusiveStartFrame(), ToFrame(0.5));
		TestEqual(TEXT("A negative length section is clamped to zero length"), Section->GetExclusiveEndFrame(), ToFrame(0.5));
	});

	It("Section reads the loop count and the first-loop-only loop delay from EmitterState", [this]()
	{
		// With Loop Behavior Multiple the timeline draws one loop per Loop Count and offsets only the first loop when the loop delay
		// applies to the first loop only. A section that does not read them draws the wrong number of loops and loop starts.
		if (BuildWithMultipleLoops(3, true) == false)
		{
			return;
		}
		UMovieSceneNiagaraEmitterSection* Section = GetSection();
		FBoolProperty* FirstLoopOnlyProperty = GetFirstLoopOnlyProperty();
		if (FirstLoopOnlyProperty == nullptr)
		{
			return;
		}
		TestEqual(TEXT("The section reads Loop Count from EmitterState"), Section->GetNumLoops(), 3);
		TestTrue(TEXT("The section reads the first-loop-only loop delay from EmitterState"), FirstLoopOnlyProperty->GetPropertyValue_InContainer(Section));
	});

	It("Editing the loop count and the first-loop-only loop delay on the section writes them to EmitterState", [this]()
	{
		// The section's loop properties are editable in the timeline's details; an edit must reach EmitterState, or the emitter keeps
		// looping with the old count and delay while the timeline shows the new ones.
		if (BuildWithMultipleLoops(3, true) == false)
		{
			return;
		}
		UMovieSceneNiagaraEmitterSection* Section = GetSection();
		FIntProperty* NumLoopsProperty = GetNumLoopsProperty();
		FBoolProperty* FirstLoopOnlyProperty = GetFirstLoopOnlyProperty();
		if (NumLoopsProperty == nullptr || FirstLoopOnlyProperty == nullptr)
		{
			return;
		}
		NumLoopsProperty->SetPropertyValue_InContainer(Section, 5);
		FirstLoopOnlyProperty->SetPropertyValue_InContainer(Section, false);
		// The first-loop-only flag is not a rapid iteration type, so writing it edits a graph pin. The section's binders then see a
		// changed graph on their next read and log this warning although no input was overridden.
		AddExpectedError(TEXT("OverridePin is no longer valid"), EAutomationExpectedErrorFlags::Contains, 0);
		NotifySectionEdited();

		FNiagaraStackFunctionInputBinder NumLoopsBinder;
		FNiagaraStackFunctionInputBinder FirstLoopOnlyBinder;
		if (BindEmitterStateInput(TEXT("NumLoops"), FNiagaraTypeDefinition::GetIntDef(), NumLoopsBinder))
		{
			TestEqual(TEXT("An edited section loop count is written to EmitterState's Loop Count"), NumLoopsBinder.GetValue<int32>(), 5);
		}
		if (BindEmitterStateInput(TEXT("StartTimeIncludedInFirstLoopOnly"), FNiagaraTypeDefinition::GetBoolDef(), FirstLoopOnlyBinder))
		{
			TestFalse(TEXT("An edited section first-loop-only flag is written to EmitterState"), FirstLoopOnlyBinder.GetValue<bool>());
		}
		TestEqual(TEXT("A loop edit leaves the loop delay"), GetLocalValue(*EmitterState, TEXT("StartTime")).Get(-1.0f), 0.5f);
		TestEqual(TEXT("A loop edit leaves the loop duration"), GetLocalValue(*EmitterState, TEXT("Length")).Get(-1.0f), 2.0f);
	});
}

#endif // WITH_DEV_AUTOMATION_TESTS
